# Lintel Windows: build and setup

## Status and prerequisites

This branch is an experimental source migration. Portable C image tests and source checks pass locally; full native compilation/linking has now passed in GitHub Actions with Xcode 26.6 and produced an unsigned IPA. Visual QA, JIT/MMU execution, Windows boot, and device compatibility remain unverified. See [the successful build](https://github.com/romaniansv-dot/Lintel/actions/runs/46480327348).

For native builds: Apple Silicon macOS, a supported Xcode/iOS SDK, Python 3, xcodegen, meson, ninja, pkg-config, autoconf, automake, libtool, and libslirp. The image provisioner additionally assumes Homebrew under `/opt/homebrew`, wimlib, QEMU's EDK2 firmware files, and macOS hdiutil/diskutil. It is **not** a general-purpose ISO installer.

## Build

From the repository root:

```sh
brew install xcodegen meson ninja pkg-config autoconf automake libtool libslirp wimlib qemu
make all
make test-core
bash windows/scripts/build_ios_deps.sh
make ios-lib
xcodegen generate --spec windows/ios/project.yml
xcodebuild -project windows/ios/Lintel.xcodeproj -scheme Lintel \
  -configuration Debug -sdk iphoneos CODE_SIGNING_ALLOWED=NO build
```

The last command is a compile/link check, not an installable signed app. Open the generated project to select your own team and unique bundle identifier before installing. There are no embedded personal signing credentials.

The dependency script cross-compiles libffi, GLib, and libslirp. It may use a libslirp patch from `HUSK_REF/patches/libslirp-v4.9.1.patch` if a matching Husk checkout is supplied; the dependency build completed successfully in the linked GitHub Actions run. No dependency downloads were executed in the local Linux development sandbox.

## Bring an existing prepared machine (preferred)

Use **Set up Windows → Import machine files**, or copy these exact names using Finder File Sharing / Files:

```text
Lintel/Documents/Machines/Win11/code.fd
Lintel/Documents/Machines/Win11/vars.fd
Lintel/Documents/Machines/Win11/windows11.img
```

`code.fd` must be ARM64 EDK2/ArmVirt firmware; `vars.fd` is its compatible writable NVRAM store. Firmware imports accept regular files of 1–64 MiB. The raw image must be a provisioned ARM64 Windows disk, 64 MiB–512 GiB in logical size. A raw VHDX, QCOW2, x86 Windows image, or installation ISO cannot simply be renamed.

Alternatively import `windows11.hvsparse` in place of the raw disk. The packed transport is little-endian HVSPARSE, not QCOW2. Import checks its header; the C unpacker validates the full stream before publishing the disk.

Imports are sequential, background copies. They can require substantial storage and time. Each file is staged before being moved into place, and existing files are never overwritten. A later failure does not roll back earlier successful files; the inventory shows what remains to import. There is no in-app destructive replace/delete button.

If a raw disk already exists, it wins over a packed image—even if both names are present. A suspicious or too-small raw disk must be backed up and moved out manually, not silently replaced. Unpacking never deletes the packed source. Once Windows has booted and you have a backup, remove the source in Files if you need the space.

## Optional Mac-side provisioning helper

Obtain your own licensed Windows 11 24H2 ARM64 retail ESD and place it at:

```text
windows/work/downloads/Win11_24H2_ARM64_en-us.esd
```

**Review `windows/scripts/provision_windows_arm64.py` before running it.** It assumes the upstream multi-image ESD layout (boot files index 1, WinPE index 2, Windows Pro index 6) and QEMU firmware paths under `/opt/homebrew/share/qemu`. Other media layouts need adaptation; inspect indexes with `wimlib-imagex info` first. The helper does not fetch or inject NetKVM; install the matching signed Windows ARM64 NetKVM driver separately for guest networking.

```sh
python3 windows/scripts/provision_windows_arm64.py
```

The helper creates its own 32 GiB work disk and a mounted installer image. It refuses existing `windows11.img`, `code.fd`, or `vars.fd`; move/back up old outputs first. It applies Windows using WinPE, then stops so you can complete Windows OOBE interactively on the Mac. **No default account, blank administrator password, auto-login, or Defender-disabling optimization is installed.**

The emulated hardware does not implement TPM/Secure Boot. The inherited WinPE script bypasses Windows hardware checks and disables automatic device encryption. This is a security/compatibility trade-off, not a compliant physical PC configuration. Use disposable, backed-up VM data; do not treat this as a hardened environment. The old security-stripping “lite” optimizer is deliberately excluded.

After interactive Windows setup, shut the guest down cleanly. To create a transfer file:

```sh
cd windows
./build/hvsparse pack work/windows11.img work/windows11.hvsparse
```

The packer refuses existing destinations. Never pack or copy a disk while the guest is writing to it. Back up both the disk and its NVRAM store.

## JIT and first launch

1. Open Lintel and import the machine.
2. Choose CPU/RAM in Settings. iOS supports 1–4 vCPUs, bounded by host cores; memory is 2–8 GiB in 256 MiB steps, further bounded at runtime by the available process/JIT allocation budget. More configured memory does not grant an iOS entitlement.
3. Enable JIT with a compatible StikDebug setup. The button invokes the external helper; it does not provide pairing, a certificate, or a universal JIT bypass.
4. Alternatively, for a trusted development-signed device, use the inherited LLDB trap handler:

```sh
bash windows/scripts/launch_device.sh YOUR_DEVICE_UDID YOUR_BUNDLE_ID
```

This requires Xcode device trust, Developer Mode, debugger access, and a compatible OS. It does not force-terminate an existing app. Shut down Windows and close Lintel before using it. The debugger script and TXM behavior remain unverified on this branch.

5. Return to Lintel, open the machine, and explicitly tap **Start Windows**. Merely activating the app never boots a guest.

Only one VM creation is allowed per process because the upstream runtime lacks complete teardown. Close/reopen after shutdown, force-stop, or native creation failure. Changing settings does not live-resize a running VM.

## Session controls

- Touch/Trackpad toggles pointer behavior; two-finger scrolling and right-click handling come from the reference input implementation.
- The keyboard button opens the system keyboard against the Metal canvas. HID input is forwarded to the guest; keyboard layouts and shortcuts require device testing.
- Larger portrait screens can use the retained laptop keyboard/trackpad deck. Layout switching is manual or viewport-based, never hinge-sensor dependent.
- **Request shutdown** sends the virtual ACPI power button. **Force stop** requires confirmation and can lose unsaved data.
- Closing the session view returns to the library; it does not stop the VM. Backgrounding iOS may suspend or terminate it. A disk flush is not a suspend snapshot.

## Guest access and diagnostics

Microphone capture defaults off and is gated in both the UI/native bridge and C audio backend. Enable it before starting the guest and grant the OS permission. On macOS, capture is disabled unless explicitly launched with `LINTEL_ALLOW_MICROPHONE=1`.

Safari handoff defaults off. Enabling it permits guest-requested localhost port forwarding for OAuth, but opening a browser sheet still requires confirmation showing the URL. It is not a complete OAuth origin-security audit. Shared folder and loopback transport implementations are inherited experimental code.

`Documents/Shared` is the deliberate guest-visible folder. No unrelated host paths should be placed there. Guest isolation, sharing path validation, networking, and multithreaded teardown still need a security review.

`Documents/boot_status.txt` contains runtime diagnostics; review it before sharing. Automatic periodic guest screenshots are disabled. Developers can opt in with `LINTEL_DEBUG_SCREENSHOT` (iOS) for debugging, understanding that captured screens may contain private guest data.

## Validation checklist before release

- Full unsigned app compilation and linking: passed. Signed installation and on-device launch: still required.
- Run `make test-core` on Apple Silicon and exercise ASID, MMU, exclusives, and unaligned memory paths.
- Boot a licensed Windows ARM64 image on actual target devices with tested JIT enablement.
- Inspect all native views at compact phone and iPad widths, Dynamic Type, light/dark mode, rotation, keyboard presentation, and import/error/unpack states.
- Verify guest input coordinates, modifiers, audio permission denial/grant, networking, Safari handoff, shutdown, and persistence after reopening.
- Confirm low-storage/out-of-memory errors preserve both source images and existing disks.

No checklist item above is implied complete by a passing portable test or source-check workflow.


## In-app downloads and JIT activation

Use Home → **Downloads & JIT setup** for firmware acquisition, prepared disk downloads, and the guided JIT flow. See [Downloads and JIT](DOWNLOADS-AND-JIT.md). Before building locally, run `python3 windows/scripts/prepare_download_catalog.py` to generate the SHA-256 catalog; the full GitHub build performs this automatically.
