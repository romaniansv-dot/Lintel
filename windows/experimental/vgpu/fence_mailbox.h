/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_GPU_FENCE_MAILBOX_H
#define LINTEL_GPU_FENCE_MAILBOX_H
#include <stdint.h>
#include "vgpu.h"
typedef struct LintelFenceMailbox LintelFenceMailbox;
/* Wake may run on an arbitrary renderer thread; it must only wake the VM
 * event loop, not re-enter this device. Cookie and wake target must outlive
 * all callbacks. One mailbox is owned by one renderer/frontend pair. */
LintelFenceMailbox *lintel_fence_mailbox_create(void (*wake)(void *),void *wake_opaque);
/* Renderer write_context_fence callback. Enqueues only; never touches the
 * device or controller, so synchronous or worker-thread retirement is safe. */
void lintel_fence_mailbox_callback(void *,uint32_t ctx,uint32_t ring,uint64_t cookie);
/* Call on the serialized VM owner loop, regularly and after a wake. Polls the
 * device, forwards queued callbacks, and publishes ready responses. Returns
 * negative on overflow, after quarantining the GPU; retain all resources and
 * reset/tear down safely. CPU fence retirement is NOT GPU quiescence proof. */
int lintel_fence_mailbox_pump(LintelFenceMailbox *,LintelVGpu *);
/* Only after native callback production has stopped AND all callbacks and
 * wake invocations have returned. Not a renderer quiescence mechanism. */
void lintel_fence_mailbox_destroy(LintelFenceMailbox *);
#endif
