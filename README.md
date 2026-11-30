# Lintel

**An experimental Windows ARM64 workspace for iPhone and iPad.**

This Windows-first rebuild uses [WindowsiOS](https://github.com/ammaarreshi/WindowsiOS) as its runtime foundation, with a new Lintel setup and session flow. It preserves attribution to WindowsiOS, [Henge](https://github.com/Leviidev/Henge), [Husk](https://github.com/Leviidev/Husk), and their contributors.

> **Development status:** source migration, not a verified release. The full ARM64 iOS app and native dependencies **compiled and linked successfully with Xcode 26.6 on GitHub Actions**, and an unsigned IPA was packaged and ZIP-validated. [Download build artifacts](https://github.com/romaniansv-dot/Lintel/actions/runs/46485390296). Physical-device installation, native visual QA, JIT execution, and Windows boot remain unverified. No performance claims are provided.

## What's different

- **Windows is the default build.** The isolated `windows/` tree contains the ARM64 translator/MMU, UEFI/ACPI platform, NVMe, USB HID, audio, networking, and Metal presentation adapted from WindowsiOS.
- **A real setup flow.** Import your prepared ARM64 firmware, NVRAM, and disk; inspect readiness before starting. An ISO alone is not a prepared machine.
- **Explicit session controls.** No guest boot on app activation. CPU and memory settings are passed to the engine; the iOS engine supports up to four vCPUs.
- **Portable layouts.** Touch/trackpad, keyboard controls, and an optional large-screen laptop deck. No dependency on a speculative hinge API or a particular foldable device.
- **Data preservation.** Imports refuse replacements. Existing raw disks take priority over packed images. Unpacking uses a temporary file and no-clobber publication; the packed source remains available.
- **Opt-in guest access.** Microphone and Safari handoff default off. Browser requests need confirmation; loopback forwarding is gated by the handoff setting. Automatic guest screenshots are disabled.
- **Your signing, not someone else's.** No upstream developer team, provisioning profile, bundle identifier, or device UDID is selected for you.

## Quick start for developers

### Portable checks (Linux or macOS)

Requires Python 3, a C compiler, and PyYAML:

```sh
python3 -m pip install PyYAML
make test
```

This compiles the actual C sparse-image tool and bounded firmware decompressor, runs 42 regression tests, and checks source/configuration invariants. It does **not** test ARM64 JIT execution, Windows boot, Swift type checking, or UIKit layout.

### Apple Silicon Mac

```sh
brew install xcodegen meson ninja pkg-config autoconf automake libtool libslirp wimlib qemu
# Windows host runner and ARM64 JIT/MMU tests:
make all
make test-core

# iOS dependency build and engine archive:
bash windows/scripts/build_ios_deps.sh
make ios-lib
xcodegen generate --spec windows/ios/project.yml
open windows/ios/Lintel.xcodeproj
```

Select the **Lintel** scheme, your own signing team and a unique bundle identifier, and build for a physical device. The deployment target is iOS 17+, but an available, compatible JIT mechanism and enough process memory are additional requirements—not guaranteed by the deployment target. Dependency cross-compilation and full linking passed in the linked GitHub Xcode build; physical-device validation is still required.

The **Build Lintel Windows IPA (experimental)** workflow runs on Windows-source changes to the remake branch and can also be launched manually. Its full Xcode build has passed and produced an unsigned IPA artifact; it does not publish a release. The IPA must be signed before installation. Intel macOS runners avoid the currently constrained ARM runner queue; they cross-compile the app for ARM64 iOS.

## Prepare and import a machine

See [the Windows guide](docs/WINDOWS.md). The app expects:

```text
Documents/Machines/Win11/
  code.fd              # ARM64 EDK2 firmware
  vars.fd              # persistent writable UEFI variables
  windows11.img        # raw, provisioned Windows ARM64 disk
  # OR windows11.hvsparse
```

Use your own licensed Windows media. Windows, firmware, drivers, pairing files, signing credentials, and disk images are **not bundled**. This is an on-device emulator, not a remote desktop client or a browser simulation.

## Important limitations

- One native VM creation/session per app launch. After shutdown, force-stop, or failed native creation, close and reopen Lintel. Safe runtime reinitialization is not implemented.
- No in-app ISO installation, guest snapshots, multiple-machine library, automatic updates, or claimed external-display support in this Windows build.
- Audio, guest networking, hardware keyboard/mouse, Safari OAuth, and desktop rendering are inherited experimental implementations and need device testing.
- iOS may suspend or terminate a background VM. Shut Windows down before closing Lintel; a disk flush is not a VM snapshot and cannot guarantee crash recovery.
- The emulated platform lacks a TPM/Secure Boot implementation. The optional provisioning helper bypasses Windows hardware checks and disables automatic device encryption; review the security trade-offs in the guide.
- `Documents/Shared` is intentionally visible to the guest over its host transport. Do not put unrelated private documents there. The emulator has not received a security isolation audit.

## Repository structure

| Path | Role |
| --- | --- |
| `windows/` | Active Windows runtime, SwiftUI app, build/provisioning scripts, tests |
| `docs/WINDOWS.md` | Build, import, JIT, and troubleshooting guide |
| `docs/MIGRATION.md` | Kept/replaced/excluded components and remaining validation |
| `docs/windows-upstream.json` | Pinned upstream commit and original import hashes |
| Root `core/`, `devices/`, `host/`, `ios/`, `third_party/`, `tl/` | Preserved legacy Henge/macOS implementation; **not linked into the Windows app** |

The retained legacy code is deliberately not intermingled with WindowsiOS's incompatible MMU/device variants. The previous working tree is also available at commit `9ed5290b6e453c0d610134cb9a9b696d5ef8b9da`. Old macOS-specific documentation describes that legacy implementation, not the active Windows build.

## License and credits

GPL-2.0-or-later. See [LICENSE](LICENSE), [third-party notices](THIRD_PARTY_NOTICES.md), and [the migration record](docs/MIGRATION.md). Upstream copyright notices are preserved. Microsoft Windows is separately licensed; no Microsoft or Apple affiliation is implied.


## Downloads and JIT setup

Home now includes **Downloads & JIT setup**: confirm downloads of missing, pinned/checksum-verified QEMU ARM64 firmware, get Microsoft's Windows ARM64 installer and provisioning instructions, or download your own prepared `.img`/`.hvsparse` disk by HTTPS URL plus SHA-256. Windows installation media is not a ready-to-run disk. App libraries are linked into the IPA; iOS users do not install build dependencies.

**JIT acceleration** checks installed signing entitlements, offers the documented StikDebug handoff or external-debugger method, verifies native generated-code execution, and gates Start until JIT is actually live. It does not bypass iOS permissions or guarantee guest performance. See [Downloads and JIT](docs/DOWNLOADS-AND-JIT.md) for requirements and validation boundaries.
