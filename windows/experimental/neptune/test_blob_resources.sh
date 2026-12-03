#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT HUP INT TERM
cc=${CC:-cc}
flags='-std=c11 -Wall -Wextra -Werror -pedantic'
# Intentional word splitting: flags are compiler options, not file paths.
$cc $flags blob_resources.c test_blob_resources.c -o "$build/test"
"$build/test"
if [ "${SANITIZE:-0}" = 1 ]; then
    $cc $flags -g -fsanitize=undefined -fno-sanitize-recover=all \
        blob_resources.c test_blob_resources.c -o "$build/ubsan"
    "$build/ubsan"
    $cc $flags -g -fsanitize=address \
        blob_resources.c test_blob_resources.c -o "$build/asan"
    ASAN_OPTIONS=detect_leaks=1 "$build/asan"
fi
# Point at a configured public include directory from the pinned upstream.
# With no renderer installed, the portable mock suite above remains runnable.
if [ -n "${VIRGL_INCLUDE:-}" ]; then
    $cc $flags -DNB_TEST_VIRGL -I"$VIRGL_INCLUDE" \
        blob_resources.c blob_virgl.c test_blob_resources.c -o "$build/binding"
    "$build/binding"
    if [ "${SANITIZE:-0}" = 1 ]; then
        $cc $flags -DNB_TEST_VIRGL -I"$VIRGL_INCLUDE" -fsanitize=undefined \
            -fno-sanitize-recover=all blob_resources.c blob_virgl.c \
            test_blob_resources.c -o "$build/binding-ubsan"
        "$build/binding-ubsan"
    fi
fi
