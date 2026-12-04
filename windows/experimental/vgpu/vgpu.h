/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_EXPERIMENTAL_VGPU_H
#define LINTEL_EXPERIMENTAL_VGPU_H
#include "virtio.h"
#include "../neptune/neptune_bridge.h"
#include "device_control.h"
#include "aperture.h"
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
/* Experimental exclusive blob-only controller binding. No 2D sharing or 3D
 * feature advertisement; the controller can receive validated blob scanout
 * commands, but requires a real host presentation/quiescence provider.
 * Controller must be fresh, empty, exclusively owned, and all renderer
 * callbacks must be forwarded on the serialized owner loop; do not call the
 * controller directly while attached. Bind before startup. Never mix with the
 * legacy 3D binding. */
int lintel_vgpu_bind_device_for_bringup(LintelVGpu *,LintelDeviceControl *);
/* Advertise VIRGL/blob/context-init only after the renderer is bound and the
 * shared aperture is attached. Must run before VirtIO status/queues start. */
int lintel_vgpu_enable_neptune_for_bringup(LintelVGpu *);
/* Attach the SAME empty aperture used by the bound controller's blob window,
 * before guest enumeration. Experimental only: no production feature bits.
 * Owner must keep the window/aperture alive through unbind/destroy.
 * This exposes an atomic host-visible BAR but does not make 3D operational. */
int lintel_vgpu_attach_aperture_for_bringup(LintelVGpu *,LintelGpuAperture *);
/* Call on the owner loop, NOT inline/reentrantly from a renderer callback;
 * queue native callbacks to that loop. */
int lintel_vgpu_signal_device_fence(LintelVGpu *,uint32_t,uint32_t,uint64_t);
/* After guest reset succeeds (status zero, all queues disabled), and after
 * stopping callback/poll/PCI access, unbind before closing the controller or
 * destroying this frontend. A failed reset must retain all objects for retry. */
int lintel_vgpu_unbind_device(LintelVGpu *);
/* Stop all device callbacks and detach from the PCI bus before destruction.
 * An attached controller prevents destruction; unbind it first. */
void lintel_vgpu_destroy(LintelVGpu *gpu);
HvVirtio *lintel_vgpu_transport(LintelVGpu *gpu);
/* Bounded drain. For the exclusive blob controller, queue notifications are
 * deferred; call this from CPU 0's owner loop outside dev_mu. It parks all
 * other guest vCPUs, then locks devices and services queues/reset/fences. */
void lintel_vgpu_poll(LintelVGpu *gpu);
/* Fail closed after lost async completion. Retains queues/resources until
 * a successful guest reset; callable only while the frontend is alive. */
void lintel_vgpu_quarantine(LintelVGpu *gpu);
#endif
