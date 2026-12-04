#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Portable protocol tests use a fake renderer, never a real GPU.
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc=${CC:-cc}
"$cc" -std=c11 -Wall -Wextra -Werror -I"$root/windows/devices" \
    "$root/windows/devices/gpu_3d_protocol.c" "$root/windows/tests/test_gpu_3d_protocol.c" -o "$tmp/protocol"
"$tmp/protocol"
"$cc" -std=c11 -Wall -Wextra -Werror -DLINTEL_ENABLE_EXPERIMENTAL_VIRGL \
    -I"$root/windows/devices" -I"$root/windows/tests/gpu_fake" \
    "$root/windows/devices/gpu_3d_protocol.c" "$root/windows/devices/gpu_3d_virgl.c" \
    "$root/windows/tests/test_gpu_3d_virgl.c" -o "$tmp/adapter"
"$tmp/adapter"
"$cc" -std=c11 -Wall -Wextra -Werror -I"$root/windows/devices" -c \
    "$root/windows/devices/gpu_3d_virgl.c" -o "$tmp/disabled.o"
