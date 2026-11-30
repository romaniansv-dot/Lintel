# Verified native build

- Full GitHub Actions build: https://github.com/romaniansv-dot/Lintel/actions/runs/46480327348
- Built source commit: `0b42c89b2174c9a20985320a124ab724ff8cb14b`
- Xcode 26.6, iPhoneOS 26.5 SDK, ARM64 target, iOS 17 minimum.
- Intel macOS host cross-compiled the complete C/assembly/Objective-C/Swift iOS application.
- Native dependencies compiled, native engine archived, app compiled and linked, and unsigned IPA packaged.
- `xcodebuild`: **BUILD SUCCEEDED**. `unzip -t`: no compressed-data errors.
- IPA SHA-256: `6d948099c4aa58b315e0204345d2a35e51cd415e047a1014cd624f91234f3775`.
- Portable regression and Swift parse/project-generation jobs also passed.

Download the Lintel-unsigned artifact from the successful run, extract it, and sign the enclosed IPA with your own certificate before installation. GitHub may require sign-in; Actions artifacts expire according to repository retention settings.

Not verified: physical-device installation/launch, native visual review, JIT activation, guest instruction execution, Windows boot, graphics/input/audio/network behavior, and performance. No Windows disk, firmware, signing identity, or pairing data is included.

The compilation log contains non-fatal API-deprecation warnings. They did not prevent compilation/linking but should be addressed during device validation.
