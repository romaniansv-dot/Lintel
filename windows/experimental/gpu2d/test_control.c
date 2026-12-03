/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned char ram[256];
static const void *map(void *c,uint64_t a,size_t n) {(void)c;return a<=sizeof ram && n<=sizeof ram-a ? ram+a : NULL;}
static void wr(unsigned char *p,unsigned v) {for(int i=0;i<4;i++)p[i]=(unsigned char)(v>>(i*8));}
static unsigned rd(unsigned char *p) {return p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24;}
int main(void) {
    Gpu2dControl g; gpu2d_control_init(&g,map,NULL,800,600);
    unsigned char q[128]={0},a[408];
    wr(q,0x100);assert(!gpu2d_control_execute(&g,q,24,a,24));
    assert(gpu2d_control_execute(&g,q,24,a,sizeof a)==408 && rd(a)==0x1101);
    assert(rd(a+32)==800 && rd(a+36)==600 && rd(a+40)==1);
    memset(q,0,sizeof q);wr(q,0x101);wr(q+4,1);q[8]=42;wr(q+24,7);wr(q+28,2);wr(q+32,4);wr(q+36,4);
    assert(gpu2d_control_execute(&g,q,40,a,24)==24 && rd(a)==0x1100 && a[8]==42);
    assert(gpu2d_control_execute(&g,q,40,a,24)==24 && rd(a)==0x1203);
    memset(q,0,sizeof q);wr(q,0x106);wr(q+24,7);wr(q+28,2);wr(q+32,0);wr(q+40,20);wr(q+48,80);wr(q+56,44);
    assert(gpu2d_control_execute(&g,q,48,a,24)==24 && rd(a)==0x1205);
    assert(gpu2d_control_execute(&g,q,64,a,24)==24 && rd(a)==0x1100);
    for(int i=0;i<256;i++)ram[i]=(unsigned char)i;
    memset(q,0,sizeof q);wr(q,0x105);wr(q+24,1);wr(q+28,1);wr(q+32,2);wr(q+36,2);wr(q+40,4);wr(q+48,7);
    assert(gpu2d_control_execute(&g,q,56,a,24)==24 && rd(a)==0x1100);
    assert(g.slots[0].image.pixels[20]==4 && g.slots[0].image.pixels[36]==80);
    memset(q,0,sizeof q);wr(q,0x103);wr(q+32,4);wr(q+36,4);wr(q+44,7);
    assert(gpu2d_control_execute(&g,q,48,a,24)==24 && rd(a)==0x1100 && g.scanout_id==7);
    memset(q,0,sizeof q);wr(q,0x200);
    assert(gpu2d_control_execute(&g,q,24,a,24)==24 && rd(a)==0x1200);
    wr(q,0x102);wr(q+24,7);
    assert(gpu2d_control_execute(&g,q,32,a,24)==24 && rd(a)==0x1100 && !g.scanout_id && !g.allocated);
    gpu2d_control_destroy(&g); puts("gpu2d control tests passed");
}
