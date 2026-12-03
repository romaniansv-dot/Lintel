/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "fb_frame_hash.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    enum { W = 13, H = 7, STRIDE = 56 };
    uint8_t frame[STRIDE * H + 1];
    memset(frame, 0, sizeof(frame));
    uint8_t *px = frame + 1; /* deliberately unaligned */
    uint64_t before[4];
    for (unsigned phase = 0; phase < 4; ++phase)
        before[phase] = hv_fb_stripe_hash(px, W, H, STRIDE, phase);
    for (unsigned y = 0; y < H; ++y) {
        for (unsigned x = 0; x < W * 4; ++x) {
            px[y * STRIDE + x] = 0x41;
            assert(hv_fb_stripe_hash(px, W, H, STRIDE, y % 4) != before[y % 4]);
            px[y * STRIDE + x] = 0;
        }
    }
    px[W * 4] = 9; /* padding must not cause a redraw */
    assert(hv_fb_stripe_hash(px, W, H, STRIDE, 0) == before[0]);
    puts("PASS: all visible pixels detected across four stripes");
}
