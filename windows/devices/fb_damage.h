/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_FB_DAMAGE_H
#define LINTEL_FB_DAMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define HV_FB_XRGB8888 UINT32_C(0x34325258)
#define HV_FB_ARGB8888 UINT32_C(0x34325241)

/* Both the shader and PNG path read four bytes per pixel. Validate the entire
 * padded allocation, not just the visible bytes in its last row. */
static inline bool hv_fb_valid_layout(uint32_t w, uint32_t h, uint32_t stride,
                                      uint32_t fourcc, size_t *bytes) {
    if (w < 64 || w > 8192 || h < 64 || h > 8192 ||
        stride < w * 4 || stride > 65536 ||
        (fourcc != HV_FB_XRGB8888 && fourcc != HV_FB_ARGB8888)) return false;
    uint64_t total = (uint64_t)stride * h;
    if (total > SIZE_MAX) return false;
    if (bytes) *bytes = (size_t)total;
    return true;
}

typedef struct HvFbDamage {
    uint32_t first_row;
    uint32_t row_count;
} HvFbDamage;

/* Copy guest pixels exactly once into an owned staging slot, then compare that
 * stable snapshot. Never use a sampled hash: it can miss cursor/text updates.
 * source and destination sizes/strides must already be validated. The caller
 * must force a full upload after an aborted/failed command or texture change.
 * Guest RAM is still written asynchronously; this is not a vblank fence. */
static inline HvFbDamage hv_fb_snapshot_rows(const uint8_t *source, size_t source_stride,
                                             uint8_t *staging, size_t staging_stride,
                                             uint8_t *previous, uint32_t w, uint32_t h,
                                             bool force_full) {
    uint32_t first = h, end = 0;
    const size_t row_bytes = (size_t)w * 4;
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *dst = staging + (size_t)y * staging_stride;
        uint8_t *old = previous + (size_t)y * staging_stride;
        memcpy(dst, source + (size_t)y * source_stride, row_bytes);
        if (force_full || memcmp(dst, old, row_bytes) != 0) {
            if (first == h) first = y;
            end = y + 1;
            memcpy(old, dst, row_bytes);
        }
    }
    return (HvFbDamage){end ? first : 0, end ? end - first : 0};
}

#endif
