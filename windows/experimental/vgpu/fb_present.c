/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "fb_present.h"
#include "../../devices/fb_display.h"
#include <errno.h>

int lintel_fb_present_blob(void *opaque,const LintelGpuScanout *s,
                           const uint8_t *pixels,uint64_t size) {
    HvFbDisplay *fb=opaque;
    if(!fb || !s) return -EINVAL;
    if(!pixels) {
        if(size) return -EINVAL;
        hv_fb_display_clear_gpu(fb);
        return 0;
    }
    return hv_fb_display_publish_gpu(fb,pixels,size,s->width,s->height,
                                     s->strides[0],s->offsets[0],s->format);
}