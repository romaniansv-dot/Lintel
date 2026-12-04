/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "device_control.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
typedef struct {uint32_t id;NbToken token;} DeviceContext;
typedef struct {uint32_t id,creator,flags;NbToken token;uint64_t size;} DeviceResource;
struct LintelDeviceControl {
    LintelNeptune bridge;
    LintelNptControl decoder;
    NbStore *store;
    LintelDeviceHost host;
    DeviceContext contexts[NB_MAX_CONTEXTS];
    DeviceResource resources[NB_MAX_RESOURCES];
    uint64_t aperture_size,alignment;
    int blocked;
};
static uint32_t r32(const uint8_t *p) {
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static uint64_t r64(const uint8_t *p) {return r32(p)|((uint64_t)r32(p+4)<<32);}
static void w32(uint8_t *p,uint32_t v) {for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));}
static void reply(uint8_t *a,const uint8_t *q,uint32_t result) {
    memset(a,0,24);w32(a,result);
    uint32_t flags=r32(q+4);
    if(flags&1) {w32(a+4,flags&3);memcpy(a+8,q+8,12);if(flags&2) a[20]=q[20];}
}
static DeviceContext *context(LintelDeviceControl *c,uint32_t id) {
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(c->contexts[i].id==id && id) return c->contexts+i;
    return NULL;
}
static DeviceResource *resource(LintelDeviceControl *c,uint32_t id) {
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) if(c->resources[i].id==id && id) return c->resources+i;
    return NULL;
}
static int quiesce(LintelDeviceControl *c) {
    /* First suspend every producer, THEN drain every device. A shared blob can
     * be referenced by multiple contexts; a per-context stop+drain in one pass
     * would let a later context submit more work against an already-drained one. */
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(c->contexts[i].id) {
        int e=c->host.suspend_context(c->host.opaque,c->contexts[i].id);
        if(e) {c->blocked=1;return e;}
    }
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(c->contexts[i].id) {
        int e=c->host.drain_context(c->host.opaque,c->contexts[i].id);
        if(e) {c->blocked=1;return e;}
    }
    return 0;
}
static int resume(LintelDeviceControl *c) {
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(c->contexts[i].id) {
        int e=c->host.resume_context(c->host.opaque,c->contexts[i].id);
        if(e) {c->blocked=1;return e;}
    }
    return 0;
}
static int destroy_context(LintelDeviceControl *c,DeviceContext *ctx) {
    int e=nb_context_destroy(c->store,ctx->token);
    if(e) {c->blocked=1;return e;}
    /* Native context has been destroyed exactly once by the store, after blob
     * cleanup. Borrowed bridge release cancels, never destroys native state. */
    (void)lintel_neptune_context_destroy(&c->bridge,ctx->id);
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) if(c->resources[i].creator==ctx->id)
        memset(c->resources+i,0,sizeof c->resources[i]);
    memset(ctx,0,sizeof *ctx);return 0;
}
int lintel_device_open(LintelDeviceControl **out,const LintelNeptuneApi *bridge,
                       const NbApi *api,const NbMemory *memory,const LintelDeviceHost *host) {
    if(!out || *out || !host || !host->suspend_context || !host->drain_context || !host->resume_context) return -EINVAL;
    LintelDeviceControl *c=calloc(1,sizeof *c);if(!c) return -ENOMEM;
    int e=lintel_neptune_open(&c->bridge,bridge);
    if(e) {free(c);return e;}
    e=nb_open(&c->store,api,memory);
    if(e) {lintel_neptune_close(&c->bridge);free(c);return e;}
    c->aperture_size=memory->aperture_size;c->alignment=memory->alignment;
    c->host=*host;lintel_npt_control_init(&c->decoder,&c->bridge);*out=c;return 0;
}
size_t lintel_device_execute(LintelDeviceControl *c,uint64_t ticket,const uint8_t *q,
                             size_t len,uint8_t *a,size_t cap) {
    if(!c || !q || !a || len<24 || cap<24) return 0;
    reply(a,q,0x1205);
    uint32_t op=r32(q),flags=r32(q+4),id=r32(q+16);
    if(c->blocked) {reply(a,q,0x1200);return 24;}
    if((flags&~3u) || ((flags&2) && !(flags&1)) || q[21] || q[22] || q[23] ||
       (!(flags&2) && q[20]) || ((flags&2) && op!=0x207)) return 24;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++)
        if(c->decoder.requests[i].active && c->decoder.requests[i].ticket==ticket) return 24;
    DeviceContext *ct=context(c,id);
    int e=-EINVAL;
    switch(op) {
    case 0x108:
        if(len!=32 || r32(q+28)) return 24;
        return lintel_npt_control_execute(&c->decoder,ticket,q,len,a,cap);
    case 0x109:
        if(len!=32) return 24;
        return lintel_npt_control_execute(&c->decoder,ticket,q,len,a,cap);
    case 0x207:
        if(len<32 || r32(q+28)) return 24;
        return lintel_npt_control_execute(&c->decoder,ticket,q,len,a,cap);
    case 0x200: {
        if(len!=96 || !id || ct || r32(q+24)>64 || r32(q+28)!=7) return 24;
        DeviceContext *slot=NULL;
        for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(!c->contexts[i].id) {slot=c->contexts+i;break;}
        if(!slot) break;
        NbToken token;
        e=nb_context_create_named(c->store,id,(const char *)q+32,r32(q+24),&token);
        if(e) break;
        *slot=(DeviceContext){id,token};
        e=lintel_neptune_context_borrow(&c->bridge,id);
        if(e) c->blocked=1; /* Retain native ownership for explicit reset retry. */
        break;
    }
    case 0x201:
        if(len!=24 || !ct) return 24;
        e=quiesce(c);if(!e) e=destroy_context(c,ct);
        if(!e) e=resume(c);
        break;
    case 0x10c: {
        if(len<56 || !ct) return 24;
        uint32_t rid=r32(q+24),count=r32(q+36);
        if(!rid || resource(c,rid) || count>NB_MAX_IOVS || len!=56+(size_t)count*16) return 24;
        DeviceResource *slot=NULL;
        for(unsigned i=0;i<NB_MAX_RESOURCES;i++) if(!c->resources[i].id) {slot=c->resources+i;break;}
        if(!slot) break;
        NbGuestSpan spans[NB_MAX_IOVS];
        for(uint32_t i=0;i<count;i++) {
            const uint8_t *p=q+56+(size_t)i*16;
            if(r32(p+12)) return 24;
            spans[i]=(NbGuestSpan){r64(p),r32(p+8)};
        }
        NbToken token;
        e=nb_create(c->store,rid,ct->token,r32(q+28),r32(q+32),r64(q+40),r64(q+48),spans,count,&token);
        if(!e) *slot=(DeviceResource){.id=rid,.creator=id,.flags=r32(q+32),.token=token,.size=r64(q+48)};
        break;
    }
    case 0x202: case 0x203: case 0x102: case 0x208: case 0x209: {
        if(len!=(op==0x208?40u:32u) || r32(q+28)) return 24;
        if((op==0x202 || op==0x203)?!ct:id!=0) return 24;
        DeviceResource *r=resource(c,r32(q+24));if(!r) return 24;
        if(op==0x202) e=nb_attach(c->store,ct->token,r->token);
        else if(op==0x208) {
            if(cap<32) return 0; /* No side effect without response capacity. */
            uint64_t offset=r64(q+32);
            if(!(r->flags & NB_MAPPABLE) || offset%c->alignment || r->size%c->alignment ||
               offset>c->aperture_size || r->size>c->aperture_size-offset) return 24;
            uint32_t info;
            e=quiesce(c);if(e) break; /* map rollback can unmap native memory */
            e=nb_map(c->store,r->token,offset,&info);
            if(e) c->blocked=1; /* Conservatively quarantine any failed rollback. */
            if(!e) e=resume(c);
            if(!e) {reply(a,q,0x1106);w32(a+24,info);w32(a+28,0);return 32;}
        } else {
            e=quiesce(c);if(e) break;
            if(op==0x203) e=nb_detach(c->store,ct->token,r->token);
            else if(op==0x209) e=nb_unmap(c->store,r->token);
            else {e=nb_unref(c->store,r->token);if(!e) memset(r,0,sizeof *r);}
            if(e) c->blocked=1;
            if(!e) e=resume(c);
        }
        break;
    }
    default:return 24; /* Exclusive blob-only namespace; never delegate 2D. */
    }
    reply(a,q,e?0x1200:0x1100);return 24;
}
int lintel_device_is_blocked(const LintelDeviceControl *c) {return c && c->blocked;}
int lintel_device_take_response(LintelDeviceControl *c,uint64_t *ticket,uint8_t a[24]) {
    return c && !c->blocked?lintel_npt_control_take_response(&c->decoder,ticket,a):0;
}
int lintel_device_signal_fence(LintelDeviceControl *c,uint32_t id,uint32_t ring,uint64_t cookie) {
    return c?lintel_neptune_signal_fence(&c->bridge,id,ring,cookie):0;
}
int lintel_device_reset(LintelDeviceControl *c) {
    if(!c) return -EINVAL;
    c->blocked=1;
    int e=quiesce(c);if(e) return e;
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(c->contexts[i].id) {
        e=destroy_context(c,c->contexts+i);if(e) return e;
    }
    /* All borrowed contexts gone, so legacy reset cannot destroy native state. */
    lintel_npt_control_reset(&c->decoder);c->blocked=0;return 0;
}
int lintel_device_close(LintelDeviceControl **out) {
    if(!out || !*out) return -EINVAL;
    LintelDeviceControl *c=*out;
    int e=lintel_device_reset(c);if(e) return e;
    e=nb_close(&c->store);if(e) {c->blocked=1;return e;}
    lintel_neptune_close(&c->bridge);free(c);*out=NULL;return 0;
}
