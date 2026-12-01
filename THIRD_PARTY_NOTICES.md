# Lintel third-party notices

Lintel's Windows runtime is a derivative of [ammaarreshi/WindowsiOS](https://github.com/ammaarreshi/WindowsiOS) at commit `0071d6975287fd720b9046dfd3bd80b6f2aa765e`, itself based on [Leviidev/Henge](https://github.com/Leviidev/Henge) and [Leviidev/Husk](https://github.com/Leviidev/Husk), with their contributors and dependencies.

The complete upstream WindowsiOS notice text is preserved in [windows/THIRD_PARTY_NOTICES.md](windows/THIRD_PARTY_NOTICES.md). Source copyright notices and GPL-2.0-or-later terms are retained. See [LICENSE](LICENSE), [windows/LICENSE](windows/LICENSE), and [docs/MIGRATION.md](docs/MIGRATION.md) for the derivative work's scope and modifications.

The original Lintel/Henge tree is retained but is not linked into the active Windows app; its historical notices remain in [docs/licensing.md](docs/licensing.md) and its source/dependency directories. Upstream notice claims about dependencies, device verification, or performance are upstream statements, not verification of this build.

The active Windows app additionally links libslirp, GLib, libintl, PCRE2, and libffi when built. Their applicable licenses, source offers, and redistribution notices must accompany distributed binaries as required. This source migration does not assert completion of a binary redistribution compliance review. No dependency binaries, Microsoft Windows, firmware, drivers, or Apple operating-system components are bundled.

Windows is a Microsoft trademark. Lintel is not affiliated with Microsoft or Apple.


## Optional downloaded firmware

The in-app firmware catalog points to QEMU v9.2.0 commit ae35f033b874c627d81d51070187fbf55f0bf1a7 (EDK2 stable202302). Firmware is downloaded on user confirmation, not bundled. Full EDK2/OpenSSL/other notices are preserved verbatim in windows/ios/Sources/Resources/EDK2-LICENSES.txt and shown in the app. No StikJIT binary, StikDebug implementation, or AGPL framework is embedded; Lintel interoperates with the external StikDebug app through its documented URL scheme.
