#!/bin/bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
OUT="$ROOT/build/ios-dxmt"
mkdir -p "$OUT"
python3 ci/ios-dxmt/check-pins.py
# Apply a reviewed, version-pinned embedder API patch after checking source pins.
PATCH="$ROOT/ci/ios-dxmt/patches/dxmt-gpu-idle.patch"
git -C upstream-dxmt apply --check "$PATCH"
git -C upstream-dxmt apply "$PATCH"
DXN="$ROOT/upstream-dxmt/subprojects/directx-native"
PATCH_DXN="$ROOT/ci/ios-dxmt/patches/dxn-ios-sandbox-tmpfile.patch"
git -C "$DXN" apply --check "$PATCH_DXN"
git -C "$DXN" apply "$PATCH_DXN"
# Force POSIX shm denial on the macOS build host and verify the sandbox-safe
# TMPDIR fd fallback is private, mapped, close-on-exec, and immediately unlinked.
xcrun --sdk macosx clang -D_DARWIN_C_SOURCE -DDXN_SHM_OPEN=dxn_test_shm_open \
  -std=c11 -Wall -Wextra -Werror -I "$DXN/include" -I "$DXN/src" \
  -c "$DXN/src/dxn_shm_darwin.c" -o "$OUT/dxn-shm-darwin-test.o"
xcrun --sdk macosx clang -D_DARWIN_C_SOURCE -std=c11 -Wall -Wextra -Werror \
  -I "$DXN/include" -I "$DXN/src" \
  ci/ios-dxmt/tests/test_shm_sandbox_fallback.c \
  "$OUT/dxn-shm-darwin-test.o" "$DXN/src/dxn_log.c" \
  -o "$OUT/test-dxn-shm-sandbox-fallback"
"$OUT/test-dxn-shm-sandbox-fallback"
SDK=$(xcrun --sdk iphoneos --show-sdk-path)
export SDK OUT
python3 - <<'PY'
import os, pathlib
s = pathlib.Path('ci/ios-dxmt/iphoneos-arm64.ini.in').read_text()
pathlib.Path(os.environ['OUT'], 'iphoneos-arm64.ini').write_text(s.replace('@SDK@', os.environ['SDK']))
PY
cat > "$OUT/native.ini" <<'INI'
[binaries]
c = ['xcrun', '--sdk', 'macosx', 'clang']
cpp = ['xcrun', '--sdk', 'macosx', 'clang++']
INI
# LLVM's installed target headers and iOS archives are passed directly, as the
# fork's airconv/darwin/meson.build expects. No executable llvm-config is used.
meson setup "$OUT/dxmt" upstream-dxmt \
  --cross-file "$OUT/iphoneos-arm64.ini" --native-file "$OUT/native.ini" \
  --buildtype release --prefix "$OUT/install" --libdir lib --wrap-mode=nodownload \
  -Dnative_llvm_path="$OUT/llvm-ios" -Denable_tests=false \
  -Denable_d3d12=false -Denable_nvapi=false -Denable_nvngx=false
meson compile -C "$OUT/dxmt" -j "${JOBS:-3}" -v
meson install -C "$OUT/dxmt" --no-rebuild
LIB="$OUT/install/lib/libdxmt-native.dylib"
test -s "$LIB"
# Distribution artifact is not signed for a device; the embedding app must sign.
install_name_tool -id @rpath/libdxmt-native.dylib "$LIB"
if codesign -d "$LIB" >/dev/null 2>&1; then codesign --remove-signature "$LIB"; fi
python3 ci/ios-dxmt/verify-macho.py "$LIB"
nm -gU "$LIB" > "$OUT/exports.txt"
for symbol in _D3D11CreateDevice _dxmt_native_abi_version _dxmt_event_create _dxmt_d3d11_buffer_bind_external_fd _dxmt_d3d11_wait_idle; do
  grep -Eq "[[:space:]]${symbol}$" "$OUT/exports.txt"
done
otool -L "$LIB" | tee "$OUT/dylib-dependencies.txt"
# otool's first line is the inspected file's absolute path, not a dependency.
python3 ci/ios-dxmt/check-dylib-dependencies.py "$OUT/dylib-dependencies.txt"
# AIR commands must explicitly use the device SDK and iOS AIR, not macOS AIR.
ninja -C "$OUT/dxmt" -t commands > "$OUT/commands.txt"
grep -- '--target=air64-apple-ios16.0' "$OUT/commands.txt"
if grep -E -- 'air64-apple-macos|air64-apple-ios[^ ]*-simulator' "$OUT/commands.txt"; then exit 1; fi
# Public embedder header is compiled with the installed dependency headers.
printf '#include <dxmt-native/dxmt_native.h>\nint main(void) { return dxmt_native_abi_version() == 0; }\n' > "$OUT/header-smoke.c"
xcrun --sdk iphoneos clang --target=arm64-apple-ios16.0 -isysroot "$SDK" \
  -Werror -fsyntax-only -I "$OUT/install/include" "$OUT/header-smoke.c"
mkdir -p "$OUT/install/licenses" "$OUT/install/provenance"
cp upstream-dxmt/LICENSE upstream-dxmt/COPYING.LIB "$OUT/install/licenses/"
cp upstream-llvm/llvm/LICENSE.TXT "$OUT/install/licenses/LLVM-LICENSE.TXT"
cp upstream-dxmt/subprojects/directx-native/LICENSE "$OUT/install/licenses/directx-native-LICENSE"
cp ci/ios-dxmt/pins.json ci/ios-dxmt/patches/dxmt-gpu-idle.patch \
  ci/ios-dxmt/patches/dxn-ios-sandbox-tmpfile.patch "$OUT/install/provenance/"
cp "$OUT/exports.txt" "$OUT/dylib-dependencies.txt" "$OUT/commands.txt" \
  "$OUT/iphoneos-arm64.ini" "$OUT/llvm-ios/target-CMakeCache.txt" "$OUT/install/provenance/"
{
  xcodebuild -version
  xcrun --sdk iphoneos --show-sdk-version
  xcrun clang --version
  meson --version
  cmake --version
  git rev-parse HEAD
  printf 'run=https://github.com/%s/actions/runs/%s\n' "${GITHUB_REPOSITORY:-local}" "${GITHUB_RUN_ID:-local}"
} > "$OUT/install/provenance/toolchain.txt"
(cd "$OUT/install" && find . -type f ! -name SHA256SUMS -exec shasum -a 256 {} \; > SHA256SUMS)
tar -czf "$OUT/dxmt-iphoneos-arm64-unsigned.tar.gz" -C "$OUT/install" .
