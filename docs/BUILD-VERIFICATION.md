# Verified native build — downloads and JIT setup

- Successful full native build: https://github.com/romaniansv-dot/Lintel/actions/runs/46485390296
- Built source commit: `cc1cabff8d4eb3007b0a4cc31a04a54c4f123055`
- Download unsigned IPA artifact: https://github.com/romaniansv-dot/Lintel/actions/runs/46485390296/artifacts/15410935541
- Xcode 26.6, iPhoneOS 26.5 SDK, ARM64 Release target, iOS 17 minimum.
- Complete native dependency build, engine archive, Swift/Objective-C/C compile and link: passed.
- `xcodebuild`: **BUILD SUCCEEDED**. IPA ZIP integrity: passed.
- Package contains runtime-downloads.json, full EDK2 licenses, and the matching henge-jit.js script.
- Firmware preparation fetched the pinned public QEMU sources, verified Git object identity, tested bounded expansion, and generated the runtime SHA-256 catalog before compilation. Firmware itself is not bundled.
- IPA SHA-256: `791b7668d0241eb98bf9aab3cb966692f56e630f2c08fbcc264f03ee269e6cdd`.
- 42 portable regression tests and 56 source/configuration checks passed locally and in CI; Swift parsing/project generation also passed.

Download Lintel-unsigned-5, extract it, and sign Lintel-unsigned.ipa with a compatible development signing method that preserves get-task-allow. GitHub sign-in may be required; artifacts expire under repository retention settings.

Not verified on a physical device: installation/launch, native visual QA, firmware guest boot, StikDebug handoff, installed-entitlement/TXM discovery, JIT execution, Windows boot, guest IO, and performance. JIT readiness in the app is based on its native executable-code self-test, but that device path has not been exercised here. The app does not bypass iOS signing/pairing and no Windows image is provided.

The build has non-fatal inherited audio API deprecation warnings. These do not prevent compilation but remain follow-up work. Main is unchanged; the update remains on the isolated remake branch and draft PR.
