/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu2d.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t ram[128];
static const void *map(void *ctx, uint64_t addr, size_t n) {
    (void)ctx; return addr<=sizeof ram && n<=sizeof ram-addr ? ram+addr : NULL;
}
int main(void) {
    Gpu2dResource r={0};
    assert(gpu2d_create(&r,0,4,GPU2D_BGRA,map,NULL));
    assert(gpu2d_create(&r,0xffffffff,0xffffffff,GPU2D_BGRA,map,NULL));
    assert(gpu2d_create(&r,4,4,99,map,NULL));
    assert(!gpu2d_create(&r,4,4,GPU2D_BGRX,map,NULL));
    for (int i=0;i<128;i++) ram[i]=(uint8_t)i;
    Gpu2dSegment invalid[]={{120,9}};
    assert(gpu2d_attach(&r,invalid,1));
    Gpu2dSegment segs[]={{0,7},{32,20},{80,37}};
    assert(!gpu2d_attach(&r,segs,3));
    assert(gpu2d_attach(&r,segs,3));
    assert(!gpu2d_transfer(&r,1,1,2,2,4));
    uint8_t expected1[]={4,5,6,32,33,34,35,36};
    uint8_t expected2[]={45,46,47,48,49,50,51,80};
    assert(!memcmp(r.pixels+20,expected1,8));
    assert(!memcmp(r.pixels+36,expected2,8));
    uint8_t snapshot[64]; memcpy(snapshot,r.pixels,64);
    assert(gpu2d_transfer(&r,3,0,2,1,0));
    assert(gpu2d_transfer(&r,0,0,4,4,UINT64_MAX));
    assert(gpu2d_transfer(&r,0,0,4,4,1));
    assert(!memcmp(snapshot,r.pixels,64));
    gpu2d_detach(&r); assert(gpu2d_transfer(&r,0,0,1,1,0));
    gpu2d_destroy(&r); gpu2d_destroy(&r);
    puts("gpu2d resource tests passed");
    return 0;
}
