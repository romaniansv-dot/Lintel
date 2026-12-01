# Lintel 0.3 native build receipt

## Download

Unsigned IPA artifact: https://github.com/romaniansv-dot/Lintel/actions/runs/46491193014/artifacts/15411348425

Build run: https://github.com/romaniansv-dot/Lintel/actions/runs/46491193014

Build logs: https://github.com/romaniansv-dot/Lintel/actions/runs/46491193014/artifacts/15413031863

Built source: d1e8d7248289fd53fc754009c406608e90ab5403

IPA SHA-256: cf3b53c85692edd8ac9dbd32c6e2953b6a2bc8bb5337a65041f1001c2b21eb3d

App version 0.3.0, build 3. Xcode 26.6 / iPhoneOS SDK 26.5, macOS Intel runner, arm64 iOS target with iOS 17 minimum. Completed successfully on 2026-11-30 at 19:10 UTC. No signing identity was used.

## Verified

- Full native dependency build, iOS ARM64 compilation and link, unsigned IPA packaging and ZIP-integrity test.
- GuidedMachineSetup.swift, MachineDashboard.swift and CloudWindowsPreparation.swift included by the generated Xcode project.
- Generated firmware SHA-256 catalog and bundled notices/helper script included in the IPA.
- Portable regression suite passed, including eight new packer tests and roundtrip through the actual C HVSPARSE unpacker.
- Real Swift importer behavior tests passed: filename aliases, ISO rejection, canonical copy, source preservation, no overwrite, staged move, duplicate canonical names, cancellation and partial-file cleanup.
- Swift source parsing and Xcode project generation passed.
- Windows preparation PowerShell parsed successfully on a Windows runner WITHOUT running disk operations or downloading installation media.

Check run: https://github.com/romaniansv-dot/Lintel/actions/runs/46491197424

The one-time upgrade writer and transformation were removed after applying source changes. Later changes are documentation/receipt-only; the application source remains the built revision above. Main remains unchanged; PR #1 remains draft.

## Not verified

This is not a signed App Store/release build, physical-device UI test, Windows boot confirmation, real-media cloud preparation test or speed benchmark. The screenshot supplied by the user showed existing firmware and green JIT in an earlier installed build; it does not verify this build's Windows boot or its experimental preparation workflow.

Only ONE Windows disk format is required. No Windows disk, license, activation, default account, signing credential or pairing file is bundled. Preserve compatible get-task-allow signing and follow device JIT requirements. The private GitHub preparation option requires a private source copy, the user's Microsoft ARM64 ISO/hash, repository-scoped token entered in-app, sufficient runner storage and the user's Actions allowance. See GUIDED-SETUP-UPGRADE.md.
