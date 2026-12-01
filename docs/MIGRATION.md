# Windows-first migration record

## Provenance

- Original Lintel tree: `9ed5290b6e453c0d610134cb9a9b696d5ef8b9da`.
- Windows runtime reference: [ammaarreshi/WindowsiOS](https://github.com/ammaarreshi/WindowsiOS), commit `0071d6975287fd720b9046dfd3bd80b6f2aa765e`.
- `windows-upstream.json` records SHA-256 hashes of the original text files retrieved at that commit, before Lintel edits. Some intentionally excluded files are listed there for import provenance; it is not a claim they are shipped or unchanged.
- Original GPL copyright/license headers are retained. `windows/THIRD_PARTY_NOTICES.md` is preserved verbatim. Those upstream descriptions and verification claims refer to WindowsiOS, not this Lintel build.

## Kept

The useful shared Henge/Husk lineage; WindowsiOS's Windows-oriented ARM64 translator and 4 KB software MMU, ACPI/UEFI/GICv3 platform, NVMe and USB devices, HDA audio, VirtIO network transport, Metal display, input deck/pointer logic, JIT bridge, sparse format compatibility, and core test sources.

The original Lintel Windows experiment already had useful CPU/RAM controls and disk selection. The new app retains those concepts, but wires them to the Windows platform, bounds them to runtime support, rejects arbitrary ISO-as-disk imports, and separates native VM execution from the Mac app.

## Replaced or added

- Root build/docs now select an isolated `windows/` runtime. This avoids mixing incompatible macOS and Windows device/MMU variants through wildcard builds.
- New Lintel home, readiness, machine-file importer, settings, and session container. Native UI rendering remains to be tested in Xcode.
- CPU/RAM preferences reach the bridge; unsupported four-plus iOS CPU configurations and malformed persisted RAM are rejected.
- Explicit Start, no boot-on-activation; conservative one-creation-per-process guard until full runtime cleanup exists.
- Safe import staging, no-clobber sparse unpack publication, bounded/little-endian sparse parsing, no replacement of existing output paths, and partial-output cleanup.
- Opt-in microphone/Safari integration, browser URL confirmation, port-forward gating, and no automatic guest screenshots.
- Portable signing, generic device launcher, source/config checks, C transport regressions, Swift parse/project-generation workflow, and manual unsigned IPA build workflow.
- Provisioner stops for interactive OOBE instead of installing a blank-password administrator and auto-login.

## Excluded from the reference

- Device-specific screenshots and all statements implying this Lintel build has been verified on particular future hardware or reaches near-native speed.
- Hinge observer API dependency; the app uses viewport/manual layout selection.
- Personal Apple team/profile/device identifiers.
- Security-stripping “lite” optimizer and offline security-policy hive tool.
- Personal-device deployment/desktop-detection scripts. Pixel diversity is not proof that Windows booted correctly.

## Legacy boundary

The original root `core/`, `devices/`, `host/`, `ios/`, `third_party/`, `tl/`, tests, and historical docs remain on this migration branch as reference/rollback material. They are not linked by `windows/Makefile` or `windows/ios/project.yml`. This is intentional preservation, not an assertion that old root source is Windows-compatible.

The old Henge IPA workflow has been replaced by a manual Windows-only build workflow. The root Makefile routes engine builds to `windows/`; old macOS packaging commands must not be used against that wrapper. To build the old implementation, check out its original commit in a separate working tree.

## Validation boundary

Run `make test` for the locally exercised portable suite. It does not compile Swift/Objective-C, execute ARM64 assembly, link Apple frameworks, or boot a guest. Native compile/link and unsigned IPA packaging subsequently passed with Xcode 26.6 on GitHub Actions. See [the successful build](https://github.com/romaniansv-dot/Lintel/actions/runs/46480327348). Full device validation remains a release blocker. An unsigned IPA artifact exists, but there is no signed release.
