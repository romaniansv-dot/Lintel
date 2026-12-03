# Native iPhone Neptune renderer source build

This builds the actual pinned virglrenderer/Neptune host library for ARM64
iPhoneOS, not a stub or a macOS binary. It is a diagnostic development build,
not an enabled Lintel runtime or evidence of guest 3D/GPU execution.

## Existing upstream thread mode

The pinned fork already supports **both** `render-server-mode=thread` and
`render-server-worker=thread`. Its src/meson.build links server sources into the
renderer library; proxy_server_create starts a socketpair-backed server thread.
No custom executable bootstrap or helper process is needed for that build mode.
The server tracks shared renderer initialization and locks renderer operations.
This discovery supersedes any assumption that the current fork is process-only.

The recipe applies two guarded, exact-match changes to proxy_server.c: omit the
macOS process-only CRT/spawn headers and kill/waitid teardown in same-process
thread builds. It changes no process-mode behavior and does not stub a platform
API. The resulting patch and build configuration are included in provenance.

## Sources and build

- virglrenderer `dd0652b13e589c4c124ea79123a3adcd85173f4f`, utmapp/virglrenderer
- libepoxy `bf98587477fe68d07b93319ece7b40a7d0e2eabe`, utmapp/libepoxy
- directx-native headers `942bd55dc51c06ec6b905bbf64ebab8e913aed43`, osy/directx-native

The matching workflow checks out these revisions; use an Intel Mac/Xcode 26
with Meson 1.10.0, Ninja 1.13.0 and pkg-config to reproduce `bash
ci/ios-neptune/build.sh`. It restricts pkg-config to the target iPhone dependency
prefix. Epoxy is a static link dependency of the upstream library; EGL, GLX,
X11, Venus and video are disabled. This does NOT add working guest OpenGL.
The runtime must use NO_VIRGL; requesting a desktop GL context is not supported.
Neptune uses directx-native **headers only**, not a second copy of its globals.

Packaging requires actual successful compile/link, ARM64/iOS-device Mach-O
checks, same-process/thread macros, public renderer exports, no helper-spawn
imports, a public-header adapter compile and a real public-API link smoke test.
The smoke image is not packaged or run. No successfully built library is
claimed until CI completes. Licenses, binary hashes and build provenance are
included; toolchain/transitive dependencies are not a complete reproducibility
lock. No app signing or public release happens here.

## Mandatory runtime integration contract

Before ANY renderer/capset query, choose `NPT_BACKEND=dxmt`; Apple's default is
D3DMetal and otherwise selects inappropriate capability flags. Set
NPT_D3D11_LIBRARY_PATH and NPT_DXGI_LIBRARY_PATH to the app's signed, compatible
DXMT native umbrella library. Verify the shared-descriptor ABI at startup.
The separate iOS DXMT recipe is PR9. A D3D11 backend is not D3D12 support.

Use the actual public renderer flags NO_VIRGL | NEPTUNE | RENDER_SERVER |
USE_EXTERNAL_BLOB and correct lifetime-owned callbacks. Initialization, capsets
or CPU ring0 completion do not establish a usable GPU or quiescence. Do not
advertise 3D based on library presence or initialization returning zero.

Still missing: validated backend/GPU startup; writable guest RAM leases;
error-returning transport and VM lifecycle integration; real CPU+GPU quiescence;
shared PCI aperture wiring; scanout/presentation; a Windows ARM64 workload and
real iPhone/iPad Metal capture. Cleanup must preserve mappings/leases on failure.
The controller in PR11 intentionally is not bound to the old void reset callback.
Production board registration and negotiated 3D features remain disabled.
