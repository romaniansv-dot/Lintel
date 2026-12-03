/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "control.h"
#include <stdlib.h>
#include <string.h>
enum { OK=0x1100, DISPLAY=0x1101, ERR=0x1200, OOM=0x1201, BAD_SCAN=0x1202,
       BAD_RES=0x1203, BAD_PARAM=0x1205 };
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p)|(uint64_t)rd32(p+4)<<32; }
static void wr32(uint8_t *p,uint32_t v) { for(int i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i)); }
static Gpu2dSlot *find(Gpu2dControl *g,uint32_t id) {
    if (!id) return NULL;
    for (int i=0;i<GPU2D_RESOURCES;i++) if (g->slots[i].id==id) return &g->slots[i];
    return NULL;
}
void gpu2d_control_init(Gpu2dControl *g,Gpu2dMapRead map,void *ctx,uint32_t w,uint32_t h) {
    memset(g,0,sizeof *g); g->map=map;g->ctx=ctx;g->preferred_width=w;g->preferred_height=h;
}
void gpu2d_control_destroy(Gpu2dControl *g) {
    for(int i=0;i<GPU2D_RESOURCES;i++) gpu2d_destroy(&g->slots[i].image);
    memset(g,0,sizeof *g);
}
static int rect_ok(Gpu2dResource *r,uint32_t x,uint32_t y,uint32_t w,uint32_t h) {
    return w && h && x<r->width && y<r->height && w<=r->width-x && h<=r->height-y;
}
size_t gpu2d_control_execute(Gpu2dControl *g,const uint8_t *q,size_t n,uint8_t *a,size_t cap) {
    if(!g || !q || !a || n<24 || cap<24) return 0;
    uint32_t cmd=rd32(q), flags=rd32(q+4), result=OK; size_t out=24;
    /* Do not mutate state if the display-info response buffer is short. */
    if(cmd==0x100 && cap<408) return 0;
    uint32_t id,x,y,w,h; Gpu2dSlot *s;
    switch(cmd) {
    case 0x100: out=408; result=DISPLAY; break;
    case 0x101: /* RESOURCE_CREATE_2D */
        if(n<40) { result=BAD_PARAM;break; }
        id=rd32(q+24);w=rd32(q+32);h=rd32(q+36);
        if(!id || find(g,id)) { result=BAD_RES;break; }
        if(!w || !h || (rd32(q+28)!=GPU2D_BGRA && rd32(q+28)!=GPU2D_BGRX) ||
           (uint64_t)w*h>GPU2D_MAX_BYTES/4) { result=BAD_PARAM;break; }
        if(g->allocated+(uint64_t)w*h*4>GPU2D_TOTAL_BYTES) { result=OOM;break; }
        s=NULL;for(int i=0;i<GPU2D_RESOURCES;i++) if(!g->slots[i].id) { s=&g->slots[i];break; }
        if(!s || gpu2d_create(&s->image,w,h,rd32(q+28),g->map,g->ctx)) { result=OOM;break; }
        s->id=id;g->allocated+=(uint64_t)w*h*4;break;
    case 0x102: /* RESOURCE_UNREF */
        if(n<32) { result=BAD_PARAM;break; }
        s=find(g,rd32(q+24));if(!s) {result=BAD_RES;break;}
        g->allocated-=(uint64_t)s->image.width*s->image.height*4;
        if(g->scanout_id==s->id) g->scanout_id=0;
        gpu2d_destroy(&s->image);s->id=0;break;
    case 0x103: /* SET_SCANOUT */
        if(n<48) { result=BAD_PARAM;break; }
        if(rd32(q+40)!=0) {result=BAD_SCAN;break;}
        id=rd32(q+44);if(!id) {g->scanout_id=0;break;}
        s=find(g,id);if(!s) {result=BAD_RES;break;}
        x=rd32(q+24);y=rd32(q+28);w=rd32(q+32);h=rd32(q+36);
        if(!rect_ok(&s->image,x,y,w,h)) {result=BAD_PARAM;break;}
        g->scanout_id=id;g->x=x;g->y=y;g->width=w;g->height=h;break;
    case 0x104: /* RESOURCE_FLUSH: validate; the transport publishes the scanout */
        if(n<48) {result=BAD_PARAM;break;}
        s=find(g,rd32(q+40));if(!s) {result=BAD_RES;break;}
        if(!rect_ok(&s->image,rd32(q+24),rd32(q+28),rd32(q+32),rd32(q+36))) result=BAD_PARAM;
        break;
    case 0x105: /* TRANSFER_TO_HOST_2D */
        if(n<56) {result=BAD_PARAM;break;}
        s=find(g,rd32(q+48));if(!s) {result=BAD_RES;break;}
        if(gpu2d_transfer(&s->image,rd32(q+24),rd32(q+28),rd32(q+32),rd32(q+36),rd64(q+40))) result=BAD_PARAM;
        break;
    case 0x106: { /* ATTACH_BACKING */
        if(n<32) {result=BAD_PARAM;break;}
        s=find(g,rd32(q+24));if(!s) {result=BAD_RES;break;}
        uint32_t count=rd32(q+28);
        if(!count || count>GPU2D_MAX_ENTRIES || count>(n-32)/16) {result=BAD_PARAM;break;}
        Gpu2dSegment *v=malloc((size_t)count*sizeof *v);if(!v) {result=OOM;break;}
        for(uint32_t i=0;i<count;i++) {v[i].addr=rd64(q+32+i*16);v[i].len=rd32(q+40+i*16);}
        if(gpu2d_attach(&s->image,v,count)) result=BAD_PARAM;
        free(v);break;
    }
    case 0x107: /* DETACH_BACKING */
        if(n<32) {result=BAD_PARAM;break;}
        s=find(g,rd32(q+24));if(!s) {result=BAD_RES;break;}
        if(!s->image.backing) {result=BAD_PARAM;break;}
        gpu2d_detach(&s->image);break;
    default: result=ERR;break; /* no unsupported 3D features */
    }
    memset(a,0,out);wr32(a,result);
    if(flags&1) {wr32(a+4,1);memcpy(a+8,q+8,12);}
    if(result==DISPLAY) {wr32(a+32,g->preferred_width);wr32(a+36,g->preferred_height);wr32(a+40,1);}
    return out;
}
