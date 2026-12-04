#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT HUP INT TERM
cd "$root"
cc=${CC:-cc}
# CFLAGS intentionally expands into compiler options; no eval is used.
$cc -std=c11 -Wall -Wextra -Werror -pthread ${CFLAGS:-} \
  -include windows/experimental/vgpu/tests/test_engine.h \
  -Iwindows/core -Iwindows/devices -Iwindows/experimental/vgpu \
  windows/devices/virtio.c windows/experimental/neptune/neptune_bridge.c \
  windows/experimental/vgpu/neptune_control.c windows/experimental/vgpu/device_control.c \
  windows/experimental/neptune/blob_resources.c \
  windows/experimental/gpu2d/gpu2d.c windows/experimental/gpu2d/control.c \
  windows/experimental/vgpu/vgpu.c windows/experimental/vgpu/aperture.c windows/experimental/vgpu/tests/test_transport.c \
  -o "$build/transport"
"$build/transport"
$cc -std=c11 -Wall -Wextra -Werror ${CFLAGS:-} -Iwindows/experimental/vgpu \
  windows/experimental/neptune/neptune_bridge.c windows/experimental/vgpu/neptune_control.c \
  windows/experimental/vgpu/tests/test_neptune_control.c -o "$build/neptune-control"
"$build/neptune-control"
$cc -std=c11 -Wall -Wextra -Werror ${CFLAGS:-} \
  windows/experimental/gpu2d/gpu2d.c windows/experimental/gpu2d/test_gpu2d.c -o "$build/resource"
"$build/resource"
$cc -std=c11 -Wall -Wextra -Werror ${CFLAGS:-} \
  windows/experimental/gpu2d/gpu2d.c windows/experimental/gpu2d/control.c \
  windows/experimental/gpu2d/test_control.c -o "$build/control"
"$build/control"

$cc -std=c11 -Wall -Wextra -Werror -pthread ${CFLAGS:-} -Iwindows/experimental/vgpu \
  windows/experimental/vgpu/aperture.c windows/experimental/vgpu/tests/test_aperture.c \
  -o "$build/aperture"
"$build/aperture"

$cc -std=c11 -Wall -Wextra -Werror ${CFLAGS:-} -Iwindows/experimental/vgpu \
  windows/experimental/neptune/blob_resources.c windows/experimental/vgpu/aperture.c \
  windows/experimental/vgpu/blob_window.c windows/experimental/vgpu/tests/test_blob_window.c \
  -o "$build/blob-window"
"$build/blob-window"

$cc -std=c11 -Wall -Wextra -Werror -pedantic ${CFLAGS:-} -Iwindows/experimental/vgpu \
  windows/experimental/neptune/neptune_bridge.c windows/experimental/neptune/blob_resources.c \
  windows/experimental/vgpu/neptune_control.c windows/experimental/vgpu/device_control.c \
  windows/experimental/vgpu/aperture.c windows/experimental/vgpu/blob_window.c \
  windows/experimental/vgpu/tests/test_device_control.c -o "$build/device-control"
"$build/device-control"
# Linux UAPI layout assertions are independent of the bytewise portable decoder.
if [ "$(uname -s)" = Linux ]; then
  $cc -std=c11 -Wall -Wextra -Werror -pthread ${CFLAGS:-} \
    -Iwindows/experimental/vgpu/tests/include -Iwindows/core -Iwindows/host -Iwindows/experimental/vgpu \
    windows/core/memop.c windows/experimental/vgpu/aperture.c \
    windows/experimental/vgpu/tests/test_guest_atomics.c -latomic -o "$build/guest-atomics"
  "$build/guest-atomics"
  # machine.c includes Arm SEV only in unrelated wake paths. Substitute NOP in
  # this disposable Linux test copy; all tested MMIO code is unchanged.
  sed 's/__asm__ volatile("sev" ::: "memory")/(void)0/g' windows/core/machine.c > "$build/machine-portable.c"
  $cc -D_GNU_SOURCE -std=c11 -Wall -Wextra -Werror -pthread -ffunction-sections -fdata-sections ${CFLAGS:-} \
    -Iwindows/experimental/vgpu/tests/include -Iwindows/core -Iwindows/host -Iwindows/devices -Iwindows/experimental/vgpu \
    "$build/machine-portable.c" windows/core/memop.c windows/devices/pcie.c windows/devices/virtio.c \
    windows/experimental/gpu2d/gpu2d.c windows/experimental/gpu2d/control.c \
    windows/experimental/neptune/neptune_bridge.c windows/experimental/neptune/blob_resources.c \
    windows/experimental/vgpu/neptune_control.c windows/experimental/vgpu/device_control.c \
    windows/experimental/vgpu/vgpu.c windows/experimental/vgpu/aperture.c \
    windows/experimental/vgpu/tests/test_guest_pci_atomics.c -Wl,--gc-sections -latomic -o "$build/guest-pci-atomics"
  "$build/guest-pci-atomics"
  $cc -std=c11 -Wall -Wextra -Werror ${CFLAGS:-} \
    windows/experimental/vgpu/tests/test_wire_layout.c -o "$build/wire-layout"
  "$build/wire-layout"
fi
