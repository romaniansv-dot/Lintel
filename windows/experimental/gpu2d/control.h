/* SPDX-License-Identifier: GPL-2.0-or-later
 * Standalone 2D control-queue prototype. Not attached to a VM. */
#ifndef LINTEL_GPU2D_CONTROL_H
#define LINTEL_GPU2D_CONTROL_H
#include "gpu2d.h"
#define GPU2D_RESOURCES 16
#define GPU2D_TOTAL_BYTES (128u * 1024u * 1024u)
typedef struct { uint32_t id; Gpu2dResource image; } Gpu2dSlot;
typedef struct {
    Gpu2dSlot slots[GPU2D_RESOURCES];
    Gpu2dMapRead map; void *ctx;
    uint32_t preferred_width, preferred_height;
    uint32_t scanout_id, x, y, width, height;
    uint64_t allocated;
} Gpu2dControl;
void gpu2d_control_init(Gpu2dControl *g, Gpu2dMapRead map, void *ctx, uint32_t w, uint32_t h);
void gpu2d_control_destroy(Gpu2dControl *g);
/* returns response length, or 0 for a short buffer/header; request and response
 * buffers must not overlap. No side effects when the response is too small. */
size_t gpu2d_control_execute(Gpu2dControl *g, const uint8_t *req, size_t len, uint8_t *resp, size_t cap);
#endif
