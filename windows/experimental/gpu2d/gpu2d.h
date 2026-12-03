/* SPDX-License-Identifier: GPL-2.0-or-later
 * Experimental VirtIO GPU 2D resource storage. Not a device or 3D backend.
 * The caller zero-initializes each resource, serializes all operations,
 * and guarantees stable guest RAM mappings until the operation returns.
 */
#ifndef LINTEL_GPU2D_H
#define LINTEL_GPU2D_H
#include <stddef.h>
#include <stdint.h>

#define GPU2D_MAX_ENTRIES 4096u
#define GPU2D_MAX_BYTES (64u * 1024u * 1024u)
/* VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM and B8G8R8X8_UNORM */
#define GPU2D_BGRA 1u
#define GPU2D_BGRX 2u

typedef struct { uint64_t addr; uint32_t len; } Gpu2dSegment;
typedef const void *(*Gpu2dMapRead)(void *ctx, uint64_t addr, size_t len);
typedef struct {
    uint32_t width, height, stride, format;
    uint8_t *pixels;
    Gpu2dSegment *backing;
    size_t count;
    uint64_t backing_size;
    Gpu2dMapRead map;
    void *ctx;
} Gpu2dResource;

int gpu2d_create(Gpu2dResource *r, uint32_t width, uint32_t height, uint32_t format,
                 Gpu2dMapRead map, void *ctx);
void gpu2d_destroy(Gpu2dResource *r);
int gpu2d_attach(Gpu2dResource *r, const Gpu2dSegment *segments, size_t count);
void gpu2d_detach(Gpu2dResource *r);
int gpu2d_transfer(Gpu2dResource *r, uint32_t x, uint32_t y,
                   uint32_t width, uint32_t height, uint64_t source_offset);
#endif
