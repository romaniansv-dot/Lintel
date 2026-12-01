# Windows Converter 0.1 — standalone unsigned iPad/iPhone app

IMPORTANT: CLOUD-BACKED, not local/offline Windows installation. The IPA still needs your private Lintel Windows conversion backend and a repository-scoped token. No JIT is needed by this converter. Existing Lintel emulator is separate.

Choose ISO / resume → confirm upload → wait → Done → share the result → Save to Files → import into Lintel. Supports Windows 11 ARM64 ISO. Exports windows11.hvsparse plus code.fd and vars.fd. Files sharing is enabled. This app has its own sandbox; export before uninstalling. Existing files are preserved. Manage/back up an already-converted disk in Files before another conversion.

The build adapts shared, executable-tested ISO validation, transport, manifest/hash, no-clobber import and pinned firmware code using asserted replacements. It does not bundle the VM or implement local WIM/ESD application, NTFS creation or Windows boot setup.

Private backend: independent private source copy with remake/windows-first, registered build-henge.yml and iso-engine.yml. Contents and Actions read/write scoped token entered only in the app, held in memory. ISO upload requires explicit confirmation. Media visible to readers of that repository. Input release parts removed after output publication; release removed after device import. Failed/cancelled transfers can persist indefinitely and need manual cleanup. Resume after complete input upload is supported with a re-entered token. Partial input uploads restart.

The Windows runner needs 40 GB free after reconstructing the ISO. Standard runners may be too small. GitHub Actions/transfer/storage charges can apply. Keep the app open during transfers. Windows license and activation not included. See docs/ISO-IMPORT.md.

No real-media conversion, physical-iPad UI or guest boot has been verified. Executable fixture tests/native compilation do not prove those work. This is experimental.

Build: prepare_download_catalog.py, converter/scripts/prepare.py, converter/scripts/icon.py, XcodeGen converter/project.yml, xcodebuild WindowsConverter scheme iphoneos CODE_SIGNING_ALLOWED=NO. The workflow publishes only the unsigned IPA/checksum as a prerelease, never Windows media or credentials. Sign/sideload yourself. GPL-2.0-or-later; full license bundled.
