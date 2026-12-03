/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "neptune_control.h"
#include <stdbool.h>
#include <string.h>
enum {OK=0x1100,CAPINFO=0x1102,CAPS=0x1103,ERROR=0x1200,BAD=0x1205};
static uint32_t rd32(const uint8_t *p) {return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void wr32(uint8_t *p,uint32_t v) {for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));}
static void header(uint8_t *response,const uint8_t *request,uint32_t result) {
    memset(response,0,24);wr32(response,result);
    uint32_t flags=rd32(request+4);
    if(flags&1) {
        wr32(response+4,flags&3);memcpy(response+8,request+8,12);
        if(flags&2) response[20]=request[20];
    }
}
void lintel_npt_control_init(LintelNptControl *c,LintelNeptune *n) {memset(c,0,sizeof *c);c->renderer=n;}
size_t lintel_npt_control_execute(LintelNptControl *c,uint64_t ticket,const uint8_t *q,size_t len,uint8_t *a,size_t cap) {
    if(!c || !q || !a || len<24 || cap<24) return 0;
    header(a,q,BAD);
    uint32_t type=rd32(q),flags=rd32(q+4),context=rd32(q+16);
    if((flags&~3u) || ((flags&2) && !(flags&1))) return 24;
    LintelNeptune *n=c->renderer;
    if(!n || !n->ready) {header(a,q,ERROR);return 24;}
    /* A retained guest request ticket is unique until consumed or reset. */
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++)
        if(c->requests[i].active && c->requests[i].ticket==ticket) return 24;
    switch(type) {
    case 0x108: /* GET_CAPSET_INFO */
        if(len!=32 || context || rd32(q+24)!=0) return 24;
        if(cap<40) return 0;
        memset(a,0,40);header(a,q,CAPINFO);wr32(a+24,LINTEL_NEPTUNE_CAPSET);
        wr32(a+28,n->cap_version);wr32(a+32,n->cap_size);return 40;
    case 0x109: /* GET_CAPSET */
        if(len!=32 || context || rd32(q+24)!=LINTEL_NEPTUNE_CAPSET || rd32(q+28)>n->cap_version) return 24;
        if(cap<24+(size_t)n->cap_size) return 0;
        if(lintel_neptune_caps(n,rd32(q+28),a+24,cap-24)) {header(a,q,ERROR);return 24;}
        header(a,q,CAPS);return 24+(size_t)n->cap_size;
    case 0x200: { /* CTX_CREATE: context_init contains Neptune capset ID */
        if(len!=96 || !context || rd32(q+24)>64 || rd32(q+28)!=LINTEL_NEPTUNE_CAPSET || (flags&2)) return 24;
        int result=lintel_neptune_context_create(n,context,(const char *)q+32,rd32(q+24));
        header(a,q,result?ERROR:OK);return 24;
    }
    case 0x201:
        if(len!=24 || !context || (flags&2)) return 24;
        header(a,q,lintel_neptune_context_destroy(n,context)?ERROR:OK);return 24;
    case 0x207: { /* SUBMIT_3D, not RESOURCE_CREATE_3D */
        if(len<32 || !context) return 24;
        size_t size=rd32(q+24);
        if(!size || (size&3) || size>LINTEL_NEPTUNE_MAX_COMMAND_BYTES || size!=len-32) return 24;
        if(!(flags&1)) {header(a,q,lintel_neptune_submit(n,context,q+32,size)?ERROR:OK);return 24;}
        if(c->next_request==UINT64_MAX) return 24;
        LintelNptRequest *pending=NULL;
        for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++)
            if(!c->requests[i].active) {pending=&c->requests[i];break;}
        if(!pending) {header(a,q,ERROR);return 24;}
        uint64_t backend=++c->next_request;
        *pending=(LintelNptRequest){.ticket=ticket,.backend_request=backend,.active=1};
        memcpy(pending->header,q,24);
        uint32_t ring=(flags&2)?q[20]:0;
        int result=lintel_neptune_submit_fenced(n,context,ring,backend,q+32,size);
        if(result && result!=LINTEL_NEPTUNE_ACCEPTED_UNFENCED) {
            memset(pending,0,sizeof *pending);header(a,q,ERROR);return 24;
        }
        /* Even an inline callback is only observable through take_response.
         * Unfenced accepted work produces a failed deferred reply, never an
         * immediate retry of commands that might already have executed. */
        return LINTEL_NPT_DEFERRED;
    }
    default:header(a,q,ERROR);return 24;
    }
}
int lintel_npt_control_take_response(LintelNptControl *c,uint64_t *ticket,uint8_t a[24]) {
    if(!c || !c->renderer || !ticket || !a) return 0;
    lintel_neptune_poll(c->renderer);
    LintelNeptuneCompletion done;
    while(lintel_neptune_take_completion(c->renderer,&done)) {
        for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) {
            LintelNptRequest *p=&c->requests[i];
            if(p->active && p->backend_request==done.request_id) {
                *ticket=p->ticket;
                header(a,p->header,done.status==LINTEL_NEPTUNE_COMPLETED?OK:ERROR);
                memset(p,0,sizeof *p);return 1;
            }
        }
    }
    return 0;
}
void lintel_npt_control_reset(LintelNptControl *c) {
    if(!c) return;
    if(c->renderer && c->renderer->ready) {
        for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++) {
            uint32_t id=c->renderer->contexts[i];
            if(id) (void)lintel_neptune_context_destroy(c->renderer,id);
        }
        LintelNeptuneCompletion discard;
        while(lintel_neptune_take_completion(c->renderer,&discard)) {}
    }
    memset(c->requests,0,sizeof c->requests);
}
