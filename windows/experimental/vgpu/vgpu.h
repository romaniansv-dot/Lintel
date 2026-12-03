/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_EXPERIMENTAL_VGPU_H
#define LINTEL_EXPERIMENTAL_VGPU_H
#include "virtio.h"
#include "../neptune/neptune_bridge.h"
#include <stddef.h>
#include <stdint.h>

/* Guest-facing modern VirtIO GPU transport. This currently exposes ONLY 2D:
 * no VIRGL, CONTEXT_INIT, BLOB, EDID, or accelerated Windows capability bits.
 * It is intentionally not instantiated by the production board. */
typedef struct LintelVGpu LintelVGpu;
typedef struct {
    void *opaque;
    /* Called synchronously under the device lock. Copy the pixels before
     * returning; never retain the resource pointer or re-enter this device. NULL means blank scanout. */
    void (*frame)(void *, const uint8_t *, uint32_t, uint32_t, uint32_t);
    /* NULL pixels hides the cursor. Images are 64x64 BGRA; copy before return. */
    void (*cursor)(void *, const uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t);
} LintelVGpuOutput;
LintelVGpu *lintel_vgpu_create(HvMachine *machine, HvPcie *bus,
                               uint32_t width, uint32_t height,
                               const LintelVGpuOutput *output);
/* Protocol bring-up ONLY, before DRIVER_OK / queue enable. Binds the owned
 * 3D decoder and deferred queue replies without advertising VIRGL/BLOB/context
 * features or a capset count. Standard Windows drivers will not select this
 * as an accelerated adapter. The renderer must outlive this device and its
 * callback forwarding must share the serialized VM device event loop. */
int lintel_vgpu_bind_neptune_for_bringup(LintelVGpu *,LintelNeptune *);
/* Stop all device callbacks and detach from the PCI bus before destruction. */
void lintel_vgpu_destroy(LintelVGpu *gpu);
HvVirtio *lintel_vgpu_transport(LintelVGpu *gpu);
/* Bounded drain: call from the VM device event loop as well as queue notify,
 * so a guest cannot monopolize a vCPU by continually extending avail.idx. */
void lintel_vgpu_poll(LintelVGpu *gpu);
#endif
