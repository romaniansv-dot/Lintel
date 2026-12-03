/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu2d.h"
#include <stdlib.h>
#include <string.h>

int gpu2d_create(Gpu2dResource *r, uint32_t w, uint32_t h, uint32_t format,
                 Gpu2dMapRead map, void *ctx) {
    if (!r || r->pixels || r->backing || !map || !w || !h || (format != GPU2D_BGRA && format != GPU2D_BGRX)) return -1;
    uint64_t bytes = (uint64_t)w * h * 4;
    if (w > UINT32_MAX / 4 || bytes > GPU2D_MAX_BYTES || bytes / 4 / w != h) return -1;
    uint8_t *p = calloc(1, (size_t)bytes);
    if (!p) return -1;
    *r = (Gpu2dResource){.width=w, .height=h, .stride=w*4, .format=format,
                         .pixels=p, .map=map, .ctx=ctx};
    return 0;
}
void gpu2d_detach(Gpu2dResource *r) {
    if (!r) return;
    free(r->backing); r->backing=NULL; r->count=0; r->backing_size=0;
}
void gpu2d_destroy(Gpu2dResource *r) {
    if (!r) return;
    gpu2d_detach(r); free(r->pixels); memset(r, 0, sizeof *r);
}
int gpu2d_attach(Gpu2dResource *r, const Gpu2dSegment *s, size_t count) {
    if (!r || !r->pixels || !s || !count || count > GPU2D_MAX_ENTRIES || r->backing) return -1;
    uint64_t total=0;
    for (size_t i=0; i<count; ++i) {
        if (!s[i].len || s[i].addr > UINT64_MAX - s[i].len ||
            total > UINT64_MAX - s[i].len || !r->map(r->ctx, s[i].addr, s[i].len)) return -1;
        total += s[i].len;
    }
    Gpu2dSegment *copy=malloc(count * sizeof *copy);
    if (!copy) return -1;
    memcpy(copy, s, count * sizeof *copy);
    r->backing=copy; r->count=count; r->backing_size=total;
    return 0;
}
/* Verify all source spans before copying; callback mappings must remain stable
 * while the caller holds its device lock. */
static int copy_backing(Gpu2dResource *r, uint64_t off, uint8_t *dst, size_t len, int write) {
    for (size_t i=0; i<r->count && len; ++i) {
        const Gpu2dSegment *s=&r->backing[i];
        if (off >= s->len) { off -= s->len; continue; }
        size_t n=s->len - (size_t)off; if (n>len) n=len;
        const void *p=r->map(r->ctx, s->addr + off, n);
        if (!p) return -1;
        if (write) { memcpy(dst, p, n); dst+=n; }
        len-=n; off=0;
    }
    return len ? -1 : 0;
}
int gpu2d_transfer(Gpu2dResource *r, uint32_t x, uint32_t y,
                   uint32_t w, uint32_t h, uint64_t off) {
    if (!r || !r->pixels || !r->backing || !w || !h || x>=r->width || y>=r->height ||
        w>r->width-x || h>r->height-y) return -1;
    uint64_t rowbytes=(uint64_t)w*4, last=(uint64_t)(h-1)*r->stride;
    if (off>r->backing_size || last>r->backing_size-off || rowbytes>r->backing_size-off-last) return -1;
    for (uint32_t row=0; row<h; ++row)
        if (copy_backing(r, off+(uint64_t)row*r->stride, NULL, (size_t)rowbytes, 0)) return -1;
    for (uint32_t row=0; row<h; ++row) {
        uint8_t *dst=r->pixels+(size_t)(y+row)*r->stride+(size_t)x*4;
        if (copy_backing(r, off+(uint64_t)row*r->stride, dst, (size_t)rowbytes, 1)) return -1;
    }
    return 0;
}
