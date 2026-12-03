/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "neptune_control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static LintelNeptune renderer;
static LintelNptControl control;
static uint32_t last_context,last_ring,submits,fences,creates;
static uint64_t last_cookie;
static int fence_error,inline_retire;
static uint8_t request[128],response[128];
static uint32_t cases;
static uint32_t rd32(const uint8_t *p) {return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void wr32(uint8_t *p,uint32_t value) {for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(value>>(8*i));}
static void cap(uint32_t id,uint32_t *version,uint32_t *size) {assert(id==7);*version=1;*size=16;}
static void fill(uint32_t id,uint32_t version,void *out) {assert(id==7 && version<=1);memset(out,0x6a,16);}
static int create(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    assert(id && flags==7 && len==4 && !memcmp(name,"test",4));creates++;return 0;
}
static void destroy(uint32_t id) {assert(id);}
static int submit(void *data,int context,int words) {assert(data && context==10 && words==2);submits++;return 0;}
static int fence(uint32_t context,uint32_t flags,uint32_t ring,uint64_t cookie) {
    assert(!flags);last_context=context;last_ring=ring;last_cookie=cookie;fences++;
    if(inline_retire) assert(lintel_neptune_signal_fence(&renderer,context,ring,cookie));
    return fence_error;
}
static void poll_context(uint32_t context) {assert(context);}
static void begin(uint32_t type) {memset(request,0,sizeof request);memset(response,0xcc,sizeof response);wr32(request,type);}
static size_t execute(uint64_t ticket,size_t len) {return lintel_npt_control_execute(&control,ticket,request,len,response,sizeof response);}
static void make_context(void) {
    begin(0x200);wr32(request+16,10);wr32(request+24,4);wr32(request+28,7);memcpy(request+32,"test",4);
    assert(execute(1,96)==24 && rd32(response)==0x1100);
}
static void make_submit(uint64_t guest_fence) {
    begin(0x207);wr32(request+4,3);memcpy(request+8,&guest_fence,8);wr32(request+16,10);request[20]=4;
    wr32(request+24,8);wr32(request+32,123);wr32(request+36,456);
}
static void fresh(void) {
    lintel_npt_control_reset(&control);lintel_neptune_close(&renderer);
    LintelNeptuneApi api={.get_cap_set=cap,.fill_caps=fill,.context_create_with_flags=create,
        .context_destroy=destroy,.submit_cmd=submit,.context_create_fence=fence,.context_poll=poll_context};
    assert(!lintel_neptune_open(&renderer,&api));lintel_npt_control_init(&control,&renderer);
    submits=fences=creates=0;fence_error=inline_retire=0;
}
int main(void) {
    uint64_t ticket=0;uint8_t reply[24];
    fresh();begin(0x108);assert(execute(1,32)==40 && rd32(response)==0x1102 && rd32(response+24)==7 && rd32(response+32)==16);cases++;
    begin(0x109);wr32(request+24,7);wr32(request+28,1);assert(execute(1,32)==40 && rd32(response)==0x1103 && response[24]==0x6a);cases++;
    assert(lintel_npt_control_execute(&control,2,request,32,response,24)==0);cases++;
    begin(0x108);wr32(request+24,1);assert(execute(1,32)==24 && rd32(response)==0x1205);cases++;
    make_context();assert(creates==1);cases++;
    make_submit(0x1122334455667788ULL);assert(execute(77,40)==LINTEL_NPT_DEFERRED);
    assert(submits==1 && fences==1 && !lintel_npt_control_take_response(&control,&ticket,reply));cases++;
    assert(execute(77,40)==24 && rd32(response)==0x1205 && submits==1);cases++;
    assert(!lintel_neptune_signal_fence(&renderer,11,last_ring,last_cookie));
    assert(lintel_neptune_signal_fence(&renderer,last_context,last_ring,last_cookie));
    memset(request,0,sizeof request); /* retained response owns its header */
    assert(lintel_npt_control_take_response(&control,&ticket,reply) && ticket==77);
    assert(rd32(reply)==0x1100 && rd32(reply+4)==3 && rd32(reply+8)==0x55667788 && rd32(reply+16)==10 && reply[20]==4);cases++;
    assert(!lintel_npt_control_take_response(&control,&ticket,reply));cases++;
    make_submit(0);wr32(request+4,0);assert(execute(78,40)==24 && rd32(response)==0x1100 && fences==1);cases++;
    make_submit(0);wr32(request+24,7);assert(execute(79,39)==24 && rd32(response)==0x1205 && submits==2);cases++;
    make_submit(0);assert(execute(79,39)==24 && rd32(response)==0x1205 && submits==2);cases++;
    make_submit(0);wr32(request+4,2);assert(execute(79,40)==24 && rd32(response)==0x1205);cases++;
    make_submit(0);wr32(request+4,4);assert(execute(79,40)==24 && rd32(response)==0x1205);cases++;
    begin(0x200);wr32(request+16,11);wr32(request+24,65);wr32(request+28,7);assert(execute(80,96)==24 && rd32(response)==0x1205 && creates==1);cases++;
    begin(0x10c);assert(execute(80,72)==24 && rd32(response)==0x1200); /* blob path not implemented or advertised */cases++;

    fresh();make_context();make_submit(9);assert(execute(101,40)==LINTEL_NPT_DEFERRED);uint64_t old=last_cookie;
    begin(0x201);wr32(request+16,10);assert(execute(102,24)==24 && rd32(response)==0x1100);
    assert(lintel_npt_control_take_response(&control,&ticket,reply) && ticket==101 && rd32(reply)==0x1200);cases++;
    make_context();make_submit(10);assert(execute(103,40)==LINTEL_NPT_DEFERRED);
    assert(last_cookie!=old && !lintel_neptune_signal_fence(&renderer,10,4,old));cases++;
    old=last_cookie;lintel_npt_control_reset(&control);
    assert(!lintel_npt_control_take_response(&control,&ticket,reply) && !lintel_neptune_signal_fence(&renderer,10,4,old));cases++;

    fresh();make_context();fence_error=3;make_submit(1);assert(execute(7,40)==LINTEL_NPT_DEFERRED);
    assert(lintel_npt_control_take_response(&control,&ticket,reply) && ticket==7 && rd32(reply)==0x1200);cases++;
    make_submit(2);assert(execute(8,40)==24 && rd32(response)==0x1200 && submits==1);cases++;
    fresh();make_context();inline_retire=1;make_submit(1);assert(execute(1,40)==LINTEL_NPT_DEFERRED);
    assert(lintel_npt_control_take_response(&control,&ticket,reply) && ticket==1 && rd32(reply)==0x1100);cases++;

    fresh();make_context();
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) {make_submit(i);assert(execute(1000+i,40)==LINTEL_NPT_DEFERRED);}
    make_submit(999);assert(execute(2000,40)==24 && rd32(response)==0x1200 && submits==LINTEL_NEPTUNE_MAX_PENDING);cases++;
    lintel_npt_control_reset(&control);assert(!lintel_npt_control_take_response(&control,&ticket,reply));cases++;
    lintel_neptune_close(&renderer);begin(0x108);assert(execute(1,32)==24 && rd32(response)==0x1200);cases++;
    printf("PASS: %u Neptune control/deferred-reply cases; renderer mocked, no GPU draw claimed\n",cases);
    return 0;
}
