#!/bin/bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
OUT="$ROOT/build/ios-neptune"
PREFIX="$OUT/deps"
mkdir -p "$OUT"
SDK=$(xcrun --sdk iphoneos --show-sdk-path)
export SDK PREFIX OUT
python3 - <<'PY'
import os,pathlib,subprocess
pins={'upstream-virgl':'dd0652b13e589c4c124ea79123a3adcd85173f4f',
'upstream-epoxy':'bf98587477fe68d07b93319ece7b40a7d0e2eabe',
'upstream-virgl/subprojects/directx-native':'942bd55dc51c06ec6b905bbf64ebab8e913aed43'}
for path,pin in pins.items():
 actual=subprocess.check_output(['git','-C',path,'rev-parse','HEAD'],text=True).strip()
 if actual!=pin: raise SystemExit('Unexpected source '+path)
patch=pathlib.Path('ci/ios-neptune/patches/virgl-renderer-gpu-quiescence.patch')
subprocess.check_call(['git','-C','upstream-virgl','apply','--check',str(pathlib.Path.cwd()/patch)])
subprocess.check_call(['git','-C','upstream-virgl','apply',str(pathlib.Path.cwd()/patch)])
# Thread mode never creates a child process. Do not compile macOS-only process
# teardown/CRT declarations into the iPhone thread-mode build.
p=pathlib.Path('upstream-virgl/src/proxy/proxy_server.c'); s=p.read_text()
old='#ifdef __APPLE__\n#include <crt_externs.h>\n#include <spawn.h>\n#endif'
assert s.count(old)==1
s=s.replace(old,'#if defined(__APPLE__) && !defined(ENABLE_SAME_PROCESS_RENDER_SERVER)\n#include <crt_externs.h>\n#include <spawn.h>\n#endif')
old="""   if (srv->pid >= 0) {
      kill(srv->pid, SIGKILL);

      siginfo_t siginfo = { 0 };
      waitid(P_PID, srv->pid, &siginfo, WEXITED);
   }"""
assert s.count(old)==1
s=s.replace(old,'#ifndef ENABLE_SAME_PROCESS_RENDER_SERVER\n'+old+'\n#endif')
p.write_text(s)
sdk=os.environ['SDK']; prefix=os.environ['PREFIX']
cross=f"""[binaries]
c = ['xcrun', '--sdk', 'iphoneos', 'clang']
cpp = ['xcrun', '--sdk', 'iphoneos', 'clang++']
objc = ['xcrun', '--sdk', 'iphoneos', 'clang']
ar = ['xcrun', '--sdk', 'iphoneos', 'ar']
strip = ['xcrun', '--sdk', 'iphoneos', 'strip']
pkg-config = 'pkg-config'
[host_machine]
system = 'darwin'
subsystem = 'ios'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = ['{prefix}/lib/pkgconfig']
[built-in options]
c_args = ['--target=arm64-apple-ios16.0', '-isysroot', '{sdk}']
cpp_args = ['--target=arm64-apple-ios16.0', '-isysroot', '{sdk}']
objc_args = ['--target=arm64-apple-ios16.0', '-isysroot', '{sdk}']
c_link_args = ['--target=arm64-apple-ios16.0', '-isysroot', '{sdk}']
cpp_link_args = ['--target=arm64-apple-ios16.0', '-isysroot', '{sdk}']
objc_link_args = ['--target=arm64-apple-ios16.0', '-isysroot', '{sdk}']
"""
pathlib.Path(os.environ['OUT'],'iphoneos.ini').write_text(cross)
PY
export PKG_CONFIG_PATH=''
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
meson setup "$OUT/epoxy" upstream-epoxy --cross-file "$OUT/iphoneos.ini" \
  --prefix "$PREFIX" --libdir lib --buildtype release --default-library static \
  --wrap-mode=nodownload -Dglx=no -Degl=no -Dx11=false -Dtests=false -Ddocs=false
meson compile -C "$OUT/epoxy" -j 3
meson install -C "$OUT/epoxy" --no-rebuild
meson setup "$OUT/renderer" upstream-virgl --cross-file "$OUT/iphoneos.ini" \
  --prefix "$PREFIX" --libdir lib --buildtype release --default-library shared \
  --wrap-mode=nodownload -Dplatforms=[] -Dneptune=true -Dvenus=false \
  -Drender-server-mode=thread -Drender-server-worker=thread \
  -Dvtest=false -Dtests=false -Dvideo=false -Dtracing=none
meson compile -C "$OUT/renderer" -j 3 -v
meson install -C "$OUT/renderer" --no-rebuild
for feature in ENABLE_NEPTUNE ENABLE_SAME_PROCESS_RENDER_SERVER ENABLE_RENDER_SERVER_WORKER_THREAD; do
  grep -Eq "^#define $feature 1$" "$OUT/renderer/config.h"
done
if grep -Eq '^#define ENABLE_RENDER_SERVER_WORKER_PROCESS 1$' "$OUT/renderer/config.h"; then exit 1; fi
PKG="$OUT/package"
mkdir -p "$PKG/lib" "$PKG/include" "$PKG/licenses" "$PKG/provenance"
LIB=$(find "$PREFIX/lib" -maxdepth 1 -type f -name 'libvirglrenderer*.dylib')
test -n "$LIB"; test "$(printf '%s\n' "$LIB" | wc -l | tr -d ' ')" = 1
cp "$LIB" "$PKG/lib/libvirglrenderer.1.dylib"
LIB="$PKG/lib/libvirglrenderer.1.dylib"
install_name_tool -id @rpath/libvirglrenderer.1.dylib "$LIB"
if codesign -d "$LIB" >/dev/null 2>&1; then codesign --remove-signature "$LIB"; fi
python3 ci/ios-neptune/verify-macho.py "$LIB"
nm -gU "$LIB" > "$PKG/provenance/exports.txt"
for symbol in _virgl_renderer_init _virgl_renderer_context_create_with_flags _virgl_renderer_resource_create_blob _virgl_renderer_context_create_fence _virgl_renderer_context_suspend _virgl_renderer_context_drain _virgl_renderer_context_resume; do
  grep -Eq "[[:space:]]${symbol}$" "$PKG/provenance/exports.txt"
done
nm -u "$LIB" > "$PKG/provenance/imports.txt"
if grep -E ' _(fork|execv|posix_spawn|posix_spawnp)$' "$PKG/provenance/imports.txt"; then
 echo 'Unexpected renderer helper-process dependency' >&2; exit 1
fi
otool -L "$LIB" | tee "$PKG/provenance/dependencies.txt"
if tail -n +2 "$PKG/provenance/dependencies.txt" | grep -E '/(opt/homebrew|usr/local|Users/)'; then exit 1; fi
cp -R "$PREFIX/include/virgl" "$PKG/include/"
mkdir -p "$PKG/include/directx-native"
cp -R upstream-virgl/subprojects/directx-native/include/directx-native/. \
  "$PKG/include/directx-native/"
# Compile the real Lintel resource adapter against INSTALLED renderer headers.
xcrun --sdk iphoneos clang --target=arm64-apple-ios16.0 -isysroot "$SDK" \
 -std=c11 -Werror -fsyntax-only -I "$PKG/include/virgl" windows/experimental/neptune/blob_virgl.c
cat > "$OUT/link-smoke.c" <<'C'
#define VIRGL_RENDERER_UNSTABLE_APIS 1
#include <virglrenderer.h>
int lintel_renderer_link_smoke(void *cookie, struct virgl_renderer_callbacks *cb) {
 int rc = virgl_renderer_init(cookie, VIRGL_RENDERER_NO_VIRGL |
  VIRGL_RENDERER_NEPTUNE | VIRGL_RENDERER_RENDER_SERVER |
  VIRGL_RENDERER_USE_EXTERNAL_BLOB, cb);
 if (rc) return rc;
 rc = virgl_renderer_context_suspend(1);
 if (rc == 0) {
  rc = virgl_renderer_context_drain(1);
  (void)virgl_renderer_context_resume(1);
 }
 return rc;
}
C
xcrun --sdk iphoneos clang --target=arm64-apple-ios16.0 -isysroot "$SDK" \
 -dynamiclib -Werror -I "$PKG/include/virgl" "$OUT/link-smoke.c" "$LIB" -o "$OUT/link-smoke.dylib"
# The link-smoke image is deliberately NOT a production runtime/bootstrap.
cp "$OUT/renderer/config.h" "$OUT/iphoneos.ini" "$PKG/provenance/"
git -C upstream-virgl diff -- src/proxy/proxy_server.c > "$PKG/provenance/ios-thread-only.patch"
for source in upstream-virgl upstream-epoxy; do
 mkdir -p "$PKG/licenses/$source"
 find "$source" -maxdepth 1 -type f \( -iname '*copying*' -o -iname '*license*' \) \
  -exec cp {} "$PKG/licenses/$source/" \;
done
cp ci/ios-neptune/README.md "$PKG/README.md"
{ xcodebuild -version; xcrun --sdk iphoneos --show-sdk-version; meson --version; git rev-parse HEAD; } > "$PKG/provenance/toolchain.txt"
(cd "$PKG" && find . -type f ! -name SHA256SUMS -exec shasum -a 256 {} \; > SHA256SUMS)
tar -czf "$OUT/neptune-iphoneos-arm64-unsigned.tar.gz" -C "$PKG" .
