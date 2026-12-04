/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_GPU_3D_PROTOCOL_H
#define LINTEL_GPU_3D_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

/* Experimental, standalone virtio-gpu command parser. This is not a complete
 * device or renderer. Callers must serialize all access, and must NOT advertise
 * 3D capabilities to a guest until resources, scanout and GPU fences work. */
#define LINTEL_GPU_MAX_CONTEXTS 64u
#define LINTEL_GPU_MAX_COMMAND_BYTES (4u * 1024u * 1024u)
#define LINTEL_GPU_MAX_CAP_BYTES (64u * 1024u)

typedef struct LintelGpu3dBackend {
    void *opaque;
    /* Return zero on success. Capsets are enumerated by index. */
    int (*cap_info)(void *, uint32_t index, uint32_t *id, uint32_t *version, uint32_t *size);
    int (*cap_read)(void *, uint32_t id, uint32_t version, void *output, uint32_t size);
    int (*context_create)(void *, uint32_t id, uint32_t init, const char *name, uint32_t length);
    void (*context_destroy)(void *, uint32_t id);
    /* The command bytes are a private copy. submit must not retain the pointer. */
    int (*submit)(void *, uint32_t id, const void *commands, uint32_t bytes);
} LintelGpu3dBackend;

typedef struct LintelGpu3dProtocol {
    LintelGpu3dBackend backend;
    uint32_t contexts[LINTEL_GPU_MAX_CONTEXTS];
} LintelGpu3dProtocol;

int lintel_gpu_3d_init(LintelGpu3dProtocol *gpu, const LintelGpu3dBackend *backend);
void lintel_gpu_3d_reset(LintelGpu3dProtocol *gpu);
/* Copies all request bytes before examining them. Response is little-endian.
 * Returns response length, or 0 when no complete response can be written.
 * Unsupported fence/ring flags are rejected, never completed prematurely. */
size_t lintel_gpu_3d_command(LintelGpu3dProtocol *gpu, const void *request, size_t request_len,
                             void *response, size_t response_capacity);
#endif
