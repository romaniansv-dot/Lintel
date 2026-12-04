# Experimental iPhone DXMT source build

This builds the headless **native ARM64 iOS 16+** backend from `utmapp/dxmt`,
not the Wine/macOS DLL path. It changes no Lintel production feature flags and
is not evidence of guest 3D, GPU execution, or App Store acceptance.

## Reproduce

Use an Intel Mac with Xcode 26 and its iPhoneOS SDK/Metal toolchain. The workflow
runs on `macos-26-intel`, has read-only repository permission and a 45-minute
budget, three compiler jobs, and cancels redundant branch builds. Source
checkouts use exact commits with `persist-credentials: false`; scripts download
nothing. Obtain the four source trees at the paths/commits in `pins.json` using
the repositories listed in `.github/workflows/ios-dxmt-backend.yml`.

Install Meson 1.10.0, Ninja 1.13.0 and CMake 3.31.6 into a virtual environment,
then from the repository root:

```sh
python3 ci/ios-dxmt/check-pins.py
bash ci/ios-dxmt/build-llvm.sh
bash ci/ios-dxmt/build-backend.sh
```

Only `build/ios-dxmt/llvm-ios` (installed target archives/headers plus target
CMake configuration) is cached, keyed by inputs and Xcode/iOS SDK. Build trees
and host tools are not cached. A cold build may exhaust the time budget;
that is a failed diagnostic attempt, never a successful backend artifact.

## Host versus target

LLVM 15.0.7 is pinned to commit `8dfdcc7...`; `d2b30c38...` is its annotated tag
object, not the source commit. The first CMake build produces an x86_64 macOS
`llvm-tblgen` that can execute on the runner. The second uses CMake's iOS system,
ARM64 compiler target and iPhoneOS sysroot, feeding it that native TableGen.
It builds only the static components from pinned DXMT's actual `llvm_deps`
list plus their CMake dependencies and target-generated public headers.

DXMT's `src/airconv/darwin/meson.build` consumes those archives/headers directly
through `native_llvm_path`; it does **not** run llvm-config. No macOS
llvm-config is relabeled as an iPhone installation. The Meson host machine
has `system=darwin`, `subsystem=ios`, and `cpu_family=aarch64`; build-machine
compilers remain macOS. This selects `iphoneos` and `air64-apple-ios16.0` in
the fork. The cross file marks target executables non-runnable.

## Native dependency ABI

Pinned DXMT's wrap requests directx-native `7258be1...`. This build deliberately
pre-checks out `942bd55...` in that subproject, matching pinned virglrenderer
macos-next `dd0652b...`. Meson downloads are disabled, and both pins and the
expected original wrap are checked. This override must compile successfully;
it is not proof of runtime ABI compatibility. Future renderer integration must
compare `dxmt_native_abi_version()` and the renderer's shared-descriptor ABI
at startup and exercise shared textures/events. Do not independently link a
second copy of directx-native event/global state into the same process.

## iOS sandbox shared-memory fallback

The pinned directx-native Darwin shared-texture allocator normally creates
POSIX shm. Under iOS App Sandbox, that can require an app-group entitlement;
this build applies a reviewed patch that falls back on `EACCES`/`EPERM` to a
0600 file in the app's absolute `TMPDIR`, unlinked immediately. The descriptor
continues to share backing by fd without requiring a group entitlement. A
macOS-host regression test forces shm denial and checks the mapped size,
close-on-exec flag, permissions, and absence of a leftover pathname. This is
not evidence of a live DXMT texture, GPU completion, or display scanout.

## Artifact contract

The backend archive is uploaded only after actual source compilation/link,
ARM64 Mach-O/iOS-device platform/minimum-version checks, export inspection,
installed-public-header compile, and checking shader commands for iOS AIR.
It contains the installed dylib/headers, licenses, SHA-256 manifest and build
provenance. The install ID is `@rpath/libdxmt-native.dylib`; no device signing
or proprietary D3DMetal/Rosetta is included. Sign/embed the dylib as part of an
authorized app build; no release is automatically published. Review LGPL
source/relinking and all bundled third-party license obligations before
redistributing. Diagnostics are separately named and never a backend package.

Still needed: compiled compatible virglrenderer Neptune backend, Lintel's
renderer/dlopen lifecycle and shared-aperture/blob callbacks, Windows ARM64
virtio-gpu/Neptune guest UMD+KMD, shared handle/fence paths, and on-device
headless D3D device/render/readback/presentation validation. Headless iOS DXMT
has no swapchains, monitors or adapters; presentation requires a separate
host-owned Metal path. Production guest-3D advertisement remains off.
