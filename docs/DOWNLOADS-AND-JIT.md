# Downloads and JIT acceleration

## In the app

Open **Downloads & JIT setup** from Home (also available under Settings and machine setup).

### Firmware

Select **Download missing firmware** and confirm. Lintel streams the QEMU ARM64 EDK2 code/variable-store templates over HTTPS, checks exact compressed sizes, pinned Git object identities and build-generated SHA-256 values, expands each with a bounded native bzip2 reader, and installs `code.fd` / `vars.fd` into `Documents/Machines/Win11` without replacing existing files. An existing writable NVRAM store is never reset by the downloader. Partial multi-file success is kept and shown in the inventory; rerun to fetch only missing files.

Source: QEMU v9.2.0, immutable commit `ae35f033b874c627d81d51070187fbf55f0bf1a7`, `pc-bios/edk2-aarch64-code.fd.bz2` and `edk2-arm-vars.fd.bz2`. This release contains EDK2-stable202302 firmware; it is a pinned compatibility baseline, not a claim of current upstream security freshness. See the bundled complete **Firmware licenses** view. Guest boot using this pair still requires physical-device validation. Firmware is downloaded only after confirmation and is not bundled in the IPA.

Developers must run `python3 windows/scripts/prepare_download_catalog.py` before Xcode builds to generate the verified SHA-256 catalog. The GitHub full-build workflow does this automatically, checking both upstream downloads and bounded decompression before compiling. An incomplete catalog is rejected at runtime rather than accepting unverified data.

### Windows

The setup screen links directly to Microsoft's Windows 11 ARM64 download page and the repository provisioning guide. A Windows ISO, VHDX, QCOW2, or ZIP is **not** a ready-to-run Lintel raw disk; downloading or renaming one does not install Windows. Prepare a `windows11.img` or `windows11.hvsparse` with the documented Mac provisioning workflow. The inherited provisioner currently expects the specific ARM64 retail ESD layout/indices documented in WINDOWS.md, not an arbitrary downloaded ISO; media conversion/extraction remains a separate user step. Use a valid Windows license.

You can import the prepared disk through Files, or enter your own HTTPS URL and the disk provider's SHA-256 in **Download and verify disk**. Use a trusted provider and checksum. A checksum supplied by an untrusted source does not establish authenticity. The app streams to temporary storage, checks SHA-256 in bounded chunks off the UI thread, validates the supported format/size, and publishes only a verified file without overwriting an existing disk. Compressed hvsparse is preferable for transfer. Unpacking still needs room for the guest disk.

Downloads contact the displayed source server and may use cellular data. URLs containing embedded username/password credentials are rejected. Redirects must stay HTTPS. Pairing data is not part of downloads. Keep Lintel open: iOS can suspend it in the background, and interrupted/cancelled downloads restart rather than resume. Completed files remain; incomplete staged output is removed. No disk conversion, Windows activation, or automatic Windows installer runs on iOS.

### App libraries

The native translator, graphics/audio bridges, libslirp, GLib, libffi, and other app dependencies are built and linked by GitHub Actions into the IPA. Users do not install these packages separately on iOS. The system bzip2 and Security libraries support firmware extraction and installed-entitlement checks.

## JIT

Lintel already contains a real ARM64 dynamic translator and 384 MiB RX/RW JIT code cache, not a simulated browser desktop. This update adds the missing user-facing activation path and readiness enforcement; it is not a measured speedup or a new hypervisor. More CPU cores or guest RAM is not necessarily faster and can increase iOS memory pressure.

1. Sign/install the IPA in a way that preserves `get-task-allow`, and enable Developer Mode.
2. Open **JIT acceleration**. Lintel checks the **installed process's entitlement**, not merely its source entitlements file.
3. Choose exactly one activation method:
   - **StikDebug**: install it from the official releases, complete its device pairing/VPN setup, and press Enable JIT. StikDebug currently documents iOS 17.4+; compatibility varies by device/iOS. The app sends the current bundle ID/PID through the documented `stikdebug://enable-jit` scheme. On TXM devices it also sends the one bundled `henge-jit.js` script as standard base64, URL-encoded by URLComponents. Users do not choose arbitrary scripts. On non-TXM devices it omits script parameters. If TXM detection is unknown, it reports that instead of assuming absent.
   - **External debugger / LLDB**: waits for your compatible debugger; on TXM use the matching Lintel script/helper, not plain debugger attachment alone. Existing Mac helper: `bash windows/scripts/launch_device.sh DEVICE_UDID [BUNDLE_ID]`. Close/shut down the previous session first; the script starts a fresh stopped app process.
On **iOS/iPadOS 27 or later**, choose **Pair on this iPhone or iPad** under StikDebug. Open StikDebug and follow **Settings → Pair a Device → Pair iPhone or iPad**; it generates and stores its own pairing file on the device. Configure the required loopback VPN and return to Lintel to enable and verify JIT. On earlier iOS versions, use StikDebug's computer pairing-file instructions. Pairing is performed by the separate StikDebug app, not by an embedded Lintel helper; neither pairing nor opening StikDebug proves JIT is ready. Never share pairing credentials. Changing or resetting the passcode can invalidate them. On-device pairing and this handoff remain unverified on a physical Lintel device. See the [StikDebug pairing guide](https://github.com/StikDebug/StikDebug/blob/main/PAIRING.md).

4. Return to Lintel. The coordinator polls while active, reports timeouts/errors, and shows **JIT ready** only when the native allocator has executed generated ARM64 test code and completed its preparation/detach path.
5. Start Windows explicitly. The app refuses to start until JIT is live and machine setup is complete. Successful helper URL opening alone never unlocks Start.

The low-level custom `brk #0x69` protocol and its matching Henge-derived script are retained. This is not StikJIT's new universal allocator protocol; do not substitute `universal.js` without porting the allocator. TXM capability detection queries the runtime device tree through IOKit SPI; unknown is surfaced. This and the Security entitlement SPI are intended for sideloaded builds, not App Store distribution.

The app does **not** ship an embedded StikJIT helper extension, cannot self-attach a debugger, and does not bypass iOS signing/pairing. For StikDebug, keep pairing credentials in StikDebug and follow its official guide. No pairing-file upload is implemented. If running inside LiveContainer, its bundle-ID setting and compatibility still need device validation. JIT usually needs enabling again after the app process exits. iOS memory limits still apply.

## Validation boundaries

Portable tests execute the real C decompressor (round trip, no-clobber, symlinks, truncation, garbage, size limits, trailing and concatenated streams), catalog fingerprint/hash validation, and the existing sparse-image regressions. Static checks cover setup resource/link integration, HTTPS/hash checks, real JIT gating and the StikDebug scheme. GitHub builds compile/link/package the full ARM64 iOS app and fetch/verify the pinned public firmware. That is not physical-device JIT or Windows-boot verification; those remain required.
