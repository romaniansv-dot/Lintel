#!/bin/bash
# Run on macOS with source checkouts prepared by the workflow; no downloads here.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
OUT="$ROOT/build/ios-dxmt"
SRC="$ROOT/upstream-llvm/llvm"
PREFIX="$OUT/llvm-ios"
JOBS=${JOBS:-3}
mkdir -p "$OUT"
COMMON=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DLLVM_TARGETS_TO_BUILD=
  -DLLVM_ENABLE_PROJECTS= -DLLVM_ENABLE_ASSERTIONS=ON
  -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_LIBXML2=OFF
  -DLLVM_ENABLE_TERMINFO=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_LIBPFM=OFF
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF
  -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF
  -DLLVM_ENABLE_BINDINGS=OFF -DLLVM_BUILD_TOOLS=OFF -DLLVM_BUILD_UTILS=OFF
  -DLLVM_ENABLE_RTTI=OFF -DLLVM_ENABLE_EH=OFF -DLLVM_ENABLE_PIC=ON
  -DLLVM_BUILD_LLVM_DYLIB=OFF -DLLVM_LINK_LLVM_DYLIB=OFF
  -DCMAKE_C_COMPILER="$(xcrun --find clang)"
  -DCMAKE_CXX_COMPILER="$(xcrun --find clang++)")
# Host tools execute on the Intel runner. They are never shipped as iPhone code.
cmake -S "$SRC" -B "$OUT/llvm-host" "${COMMON[@]}" \
  -DCMAKE_OSX_SYSROOT="$(xcrun --sdk macosx --show-sdk-path)" \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 -DLLVM_HOST_TRIPLE=x86_64-apple-darwin
cmake --build "$OUT/llvm-host" --target llvm-tblgen --parallel "$JOBS"
"$OUT/llvm-host/bin/llvm-tblgen" --version
# This is a genuine iOS cross build, not arm64 macOS and not host llvm-config.
cmake -S "$SRC" -B "$OUT/llvm-target" "${COMMON[@]}" \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_SYSTEM_PROCESSOR=arm64 \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 \
  -DCMAKE_OSX_SYSROOT="$(xcrun --sdk iphoneos --show-sdk-path)" \
  -DCMAKE_C_COMPILER_TARGET=arm64-apple-ios16.0 \
  -DCMAKE_CXX_COMPILER_TARGET=arm64-apple-ios16.0 \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
  -DLLVM_HOST_TRIPLE=arm64-apple-ios16.0 \
  -DLLVM_DEFAULT_TARGET_TRIPLE=arm64-apple-ios16.0 \
  -DLLVM_TABLEGEN="$OUT/llvm-host/bin/llvm-tblgen" \
  -DLLVM_INCLUDE_TOOLS=OFF -DLLVM_INCLUDE_UTILS=OFF
# Build/install precisely the static components that pinned DXMT actually links.
LIBS=$(python3 -c 'import re; print(" ".join(dict.fromkeys(re.findall(r"-l(LLVM\w+)", open("upstream-dxmt/src/airconv/meson.build").read()))))')
test -n "$LIBS"
# Intentional splitting of the list of CMake target names.
# shellcheck disable=SC2086
cmake --build "$OUT/llvm-target" --target llvm-headers $LIBS --parallel "$JOBS"
cmake --install "$OUT/llvm-target" --component llvm-headers
for lib in $LIBS; do cmake --install "$OUT/llvm-target" --component "$lib"; done
cp "$OUT/llvm-target/CMakeCache.txt" "$PREFIX/target-CMakeCache.txt"
