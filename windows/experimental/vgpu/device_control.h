/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_NEPTUNE_DEVICE_CONTROL_H
#define LINTEL_NEPTUNE_DEVICE_CONTROL_H
#include "neptune_control.h"
#include "../neptune/blob_resources.h"
typedef struct LintelDeviceControl LintelDeviceControl;
typedef struct {
    uint32_t scanout_id, resource_id;
    uint32_t x, y, rect_width, rect_height;
    uint32_t width, height, format;
    uint32_t strides[4], offsets[4];
} LintelGpuScanout;
typedef struct {
    void *opaque;
    /* Mandatory, synchronous, non-reentrant owner-loop callbacks. Suspend
     * prevents new CPU submissions and autonomous worker submissions for this
     * context until resume; previously submitted GPU/DMA may still be active.
     * Callbacks must not re-enter the controller. Drain waits for all
     * its already-accepted GPU/DMA work, including failed-fence submissions.
     * The controller suspends ALL contexts before draining any, since resources
     * can be shared. Suspend and drain must be idempotent for reset retry.
     * A failed callback may have partially changed execution state; ownership
     * remains retained and all contexts will be suspended/drained again. */
    int (*suspend_context)(void *,uint32_t);
    int (*drain_context)(void *,uint32_t);
    /* Mandatory: resume a quiesced live context after successful cleanup.
     * If this fails, the context may have partially resumed: the controller
     * blocks new commands and must quiesce all contexts again before cleanup. */
    int (*resume_context)(void *,uint32_t);
    /* Receives a fully validated, synchronously mapped linear BGRA/BGRX
     * snapshot after every renderer context is suspended and GPU-drained.
     * Copy the bytes before returning; do not retain pixels or re-enter. A
     * NULL pixels pointer with size 0 blanks the active scanout. */
    int (*present_blob)(void *, const LintelGpuScanout *,
                        const uint8_t *pixels, uint64_t size);
} LintelDeviceHost;
/* Owns an exclusive renderer context AND resource namespace. Blob-only: rejects
 * 2D creation and unsupported commands. NEVER combine with gpu2d/other clients
 * on the same renderer namespace; future multiplexing needs a shared allocator
 * and aggregate budget. Not connected to the production board.
 * All operations/callbacks serialized. Zero-initialize *out before open.
 * Renderer already initialized; API tables copied. No feature advertisement. */
int lintel_device_open(LintelDeviceControl **out,const LintelNeptuneApi *,
                       const NbApi *,const NbMemory *,const LintelDeviceHost *);
/* Optional real virglrenderer binding in device_virgl.c. The caller owns an
 * already initialized exclusive renderer, memory and a genuine quiescence
 * provider. Callback forwarding and all lifetime rules above still apply.
 * Merely opening this controller is not GPU startup or 3D readiness. */
int lintel_device_open_virgl(LintelDeviceControl **,const NbMemory *,const LintelDeviceHost *);
/* Input must be an owned immutable snapshot; byte lengths include ctrl header.
 * a/q MUST NOT overlap. Return conventions match neptune_control_execute. */
size_t lintel_device_execute(LintelDeviceControl *,uint64_t ticket,
                             const uint8_t *q,size_t length,uint8_t *a,size_t capacity);
/* Once blocked, the frontend must report DEVICE_NEEDS_RESET and stop I/O. */
int lintel_device_is_blocked(const LintelDeviceControl *);
int lintel_device_take_response(LintelDeviceControl *,uint64_t *,uint8_t a[24]);
int lintel_device_signal_fence(LintelDeviceControl *,uint32_t,uint32_t,uint64_t);
/* Stops submissions before quiesce. On ANY cleanup/quiesce failure enters a
 * blocked state: only reset/close retry and callbacks allowed; no RAM, window,
 * API or object may be freed. Partial cleanup is legal; failed leases retained.
 * Success cancels/discards old tickets, preserves nonrecycling store/fence IDs.
 * Host must invalidate retained virtqueue tickets AFTER successful reset.
 * Never install either function in the existing void VirtIO reset callback. */
int lintel_device_reset(LintelDeviceControl *);
int lintel_device_close(LintelDeviceControl **);
#endif
