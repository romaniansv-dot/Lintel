/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../fb_present.h"
#include "../../devices/fb_display.h"
#include "../../devices/fw_cfg.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int hv_fw_cfg_add_writable_file(HvFwCfg *fc,const char *name,uint32_t len,
                                HvFwCfgWriteCb cb,void *opaque) {
    (void)fc;(void)name;(void)len;(void)cb;(void)opaque;return 0;
}
void *hv_phys_ptr(HvMachine *m,uint64_t pa,uint64_t len) {
    (void)m;(void)pa;(void)len;return NULL;
}
int main(void) {
    HvFbDisplay fb={0};
    assert(!pthread_mutex_init(&fb.mu,NULL));
    uint8_t *src=calloc(1,1400);assert(src);
    LintelGpuScanout s={.width=16,.height=16,.format=2,
        .strides={80,0,0,0},.offsets={20,0,0,0}};
    for(unsigned y=0;y<16;y++) for(unsigned x=0;x<16*4;x++)
        src[20+y*80+x]=(uint8_t)(x+y);
    assert(!lintel_fb_present_blob(&fb,&s,src,1400));
    const uint8_t *pixels;uint32_t w,h,stride;
    assert(!hv_fb_display_lock_frame(&fb,&pixels,&w,&h,&stride));
    assert(w==16 && h==16 && stride==64);
    assert(pixels[0]==0 && pixels[1]==1 && pixels[2]==2 && pixels[3]==255);
    assert(pixels[64+4]==5 && pixels[64+7]==255);
    hv_fb_display_unlock_frame(&fb);

    s.format=1;s.strides[0]=64;s.offsets[0]=0;
    memset(src,0x5a,16*16*4);
    assert(!lintel_fb_present_blob(&fb,&s,src,16*16*4));
    assert(!hv_fb_display_lock_frame(&fb,&pixels,&w,&h,&stride));
    assert(pixels[0]==0x5a && pixels[3]==0x5a);
    hv_fb_display_unlock_frame(&fb);
    assert(!lintel_fb_present_blob(&fb,&s,NULL,0));
    assert(hv_fb_display_get_frame(&fb,&pixels,&w,&h,&stride)==-1);
    assert(lintel_fb_present_blob(&fb,&s,src,16*16*4-1)<0);
    free(src);free(fb.gpu_host);pthread_mutex_destroy(&fb.mu);
    puts("PASS: GPU blob scanout copies validated BGRA/BGRX frames safely");
    return 0;
}