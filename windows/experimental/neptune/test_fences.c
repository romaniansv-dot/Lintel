/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "neptune_bridge.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static LintelNeptune n;
static unsigned submitted, fenced, polled;
static int submit_error, fence_error, retire_inline;
static uint32_t last_context, last_ring;
static uint64_t last_cookie;
static const uint32_t commands[2]={1,2};
static void caps(uint32_t id,uint32_t *version,uint32_t *size) {
    assert(id==7);*version=0;*size=16;
}
static void fill(uint32_t id,uint32_t version,void *out) {(void)id;(void)version;memset(out,0,16);}
static int create(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    assert(id && flags==7 && len==1 && name[0]=='x');return 0;
}
static void destroy(uint32_t id) {(void)id;}
static int submit(void *data,int ctx,int words) {
    assert(data!=commands && ((uintptr_t)data&7)==0 && ctx>0 && words==2);
    assert(memcmp(data,commands,sizeof commands)==0);submitted++;return submit_error;
}
static int fence(uint32_t ctx,uint32_t flags,uint32_t ring,uint64_t cookie) {
    assert(flags==0); /* never allow mergeable fences to silently omit requests */
    fenced++;last_context=ctx;last_ring=ring;last_cookie=cookie;
    if(retire_inline) assert(lintel_neptune_signal_fence(&n,ctx,ring,cookie)==1);
    return fence_error;
}
static void poll_context(uint32_t ctx) {assert(ctx);polled++;}
static LintelNeptuneApi api(void) {
    return (LintelNeptuneApi){.get_cap_set=caps,.fill_caps=fill,.context_create_with_flags=create,
        .context_destroy=destroy,.submit_cmd=submit,.context_create_fence=fence,.context_poll=poll_context};
}
static void fresh(void) {
    lintel_neptune_close(&n);
    submitted=fenced=polled=0;submit_error=fence_error=retire_inline=0;
    LintelNeptuneApi a=api();assert(lintel_neptune_open(&n,&a)==0);
    assert(lintel_neptune_context_create(&n,10,"x",1)==0);
}
static int send(uint64_t request) {return lintel_neptune_submit_fenced(&n,10,4,request,commands,sizeof commands);}
int main(void) {
    LintelNeptuneCompletion result;
    unsigned cases=0;
    fresh();assert(send(1)==0);assert(submitted==1 && fenced==1);
    assert(lintel_neptune_take_completion(&n,&result)==0);cases++;
    assert(lintel_neptune_signal_fence(&n,10,4,last_cookie)==1);
    assert(lintel_neptune_take_completion(&n,&result)==1);
    assert(result.request_id==1 && result.context_id==10 && result.ring_index==4 && result.status==0);
    assert(lintel_neptune_take_completion(&n,&result)==0);cases++;

    fresh();assert(send(2)==0);
    assert(!lintel_neptune_signal_fence(&n,11,4,last_cookie));
    assert(!lintel_neptune_signal_fence(&n,10,5,last_cookie));
    assert(!lintel_neptune_signal_fence(&n,10,4,last_cookie+1));
    assert(!lintel_neptune_take_completion(&n,&result));cases++;
    assert(lintel_neptune_signal_fence(&n,10,4,last_cookie));
    assert(!lintel_neptune_signal_fence(&n,10,4,last_cookie));cases++;
    assert(send(2)==LINTEL_NEPTUNE_INVALID && submitted==1);cases++;
    assert(lintel_neptune_take_completion(&n,&result));
    assert(send(2)==0 && submitted==2);cases++;

    fresh();for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) assert(send(i)==0);
    assert(send(500)==LINTEL_NEPTUNE_BACKPRESSURE && submitted==LINTEL_NEPTUNE_MAX_PENDING);cases++;
    assert(lintel_neptune_signal_fence(&n,10,4,last_cookie));
    assert(send(500)==LINTEL_NEPTUNE_BACKPRESSURE); /* terminal results also consume space */
    assert(lintel_neptune_take_completion(&n,&result));
    assert(send(500)==0);cases++;

    fresh();submit_error=9;assert(send(1)==9 && fenced==0);
    submit_error=0;assert(send(1)==0);cases++;
    fresh();fence_error=5;assert(send(1)==LINTEL_NEPTUNE_ACCEPTED_UNFENCED);
    assert(submitted==1 && lintel_neptune_take_completion(&n,&result));
    assert(result.status==LINTEL_NEPTUNE_FENCE_FAILED);
    assert(send(2)==LINTEL_NEPTUNE_INVALID && submitted==1);
    assert(lintel_neptune_submit(&n,10,commands,sizeof commands)==LINTEL_NEPTUNE_INVALID);cases++;
    assert(lintel_neptune_context_destroy(&n,10)==0);
    assert(lintel_neptune_context_create(&n,10,"x",1)==0);
    fence_error=0;assert(send(2)==0);cases++;

    fresh();retire_inline=1;assert(send(1)==0);
    assert(lintel_neptune_take_completion(&n,&result) && result.status==0);cases++;
    fresh();retire_inline=1;fence_error=5;
    assert(send(1)==LINTEL_NEPTUNE_ACCEPTED_UNFENCED);
    assert(lintel_neptune_take_completion(&n,&result) && result.status==LINTEL_NEPTUNE_FENCE_FAILED);cases++;

    fresh();assert(send(1)==0);uint64_t old=last_cookie;
    assert(lintel_neptune_context_destroy(&n,10)==0);
    assert(lintel_neptune_take_completion(&n,&result) && result.status==LINTEL_NEPTUNE_CANCELLED);
    assert(lintel_neptune_context_create(&n,10,"x",1)==0);assert(send(2)==0);
    assert(last_cookie!=old && !lintel_neptune_signal_fence(&n,10,4,old));cases++;
    old=last_cookie;fresh();assert(send(3)==0);
    assert(last_cookie!=old && !lintel_neptune_signal_fence(&n,10,4,old));cases++;

    fresh();n.next_fence_cookie=UINT64_MAX;
    assert(send(1)==LINTEL_NEPTUNE_INVALID && submitted==0);cases++;
    /* Exhaustion is permanent for this bridge identity: never wrap and alias. */
    n.next_fence_cookie=0;fresh();
    LintelNeptuneApi a=api();a.context_create_fence=NULL;
    lintel_neptune_close(&n);assert(!lintel_neptune_open(&n,&a));
    assert(!lintel_neptune_context_create(&n,10,"x",1));
    assert(send(1)==LINTEL_NEPTUNE_INVALID && submitted==0);cases++;

    fresh();assert(!lintel_neptune_context_create(&n,11,"x",1));
    lintel_neptune_poll(&n);assert(polled==2);cases++;
    assert(lintel_neptune_open(&n,&a)==LINTEL_NEPTUNE_INVALID && n.ready);cases++;
    assert(lintel_neptune_submit_fenced(&n,10,4,1,commands,7)==LINTEL_NEPTUNE_INVALID && !submitted);cases++;
    assert(!send(1));old=last_cookie;
    lintel_neptune_close(&n);
    assert(!lintel_neptune_signal_fence(&n,10,4,old));cases++;
    printf("PASS: %u async fence lifecycle cases (mock backend, not a GPU test)\n",cases);
    return 0;
}
