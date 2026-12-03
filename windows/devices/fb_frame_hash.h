/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_FB_FRAME_HASH_H
#define LINTEL_FB_FRAME_HASH_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* Scan one quarter of all rows per display tick. Unlike sampling sparse
 * points, this detects small changes anywhere within four ticks without
 * scanning the entire image on every refresh. Padding is not visible. */
static inline uint64_t hv_fb_stripe_hash(const uint8_t *px, uint32_t w, uint32_t h,
                                         uint32_t stride, unsigned phase) {
    uint64_t hash = 1469598103934665603ull ^ ((uint64_t)w << 32) ^ h ^ stride ^ phase;
    const size_t bytes = (size_t)w * 4;
    for (uint32_t y = phase; y < h; y += 4) {
        const uint8_t *row = px + (size_t)y * stride;
        size_t x = 0;
        for (; x + 8 <= bytes; x += 8) {
            uint64_t word;
            memcpy(&word, row + x, sizeof(word));
            hash = (hash ^ word) * 1099511628211ull;
        }
        for (; x < bytes; ++x) hash = (hash ^ row[x]) * 1099511628211ull;
    }
    return hash ? hash : 1;
}
#endif
