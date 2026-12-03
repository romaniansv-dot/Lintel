/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "neptune_bridge.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
static int context_index(LintelNeptune *n,uint32_t id) {
    if(!id) return -1;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++) if(n->contexts[i]==id) return (int)i;
    return -1;
}
int lintel_neptune_open(LintelNeptune *n,const LintelNeptuneApi *api) {
    if(!n || !api || !api->get_cap_set || !api->fill_caps || !api->context_create_with_flags ||
       !api->context_destroy || !api->submit_cmd) return -1;
    if(n->ready) return LINTEL_NEPTUNE_INVALID;
    uint64_t serial=n->next_fence_cookie;
    memset(n,0,sizeof *n); n->next_fence_cookie=serial; n->api=*api;
    n->api.get_cap_set(LINTEL_NEPTUNE_CAPSET,&n->cap_version,&n->cap_size);
    if(!n->cap_size || n->cap_size>LINTEL_NEPTUNE_MAX_CAP_BYTES) {
        memset(n,0,sizeof *n); n->next_fence_cookie=serial; return -1;
    }
    n->ready=1; return 0;
}
void lintel_neptune_close(LintelNeptune *n) {
    if(!n) return;
    uint64_t serial=n->next_fence_cookie;
    int was_ready=n->ready; n->ready=0; /* reject callbacks during teardown */
    if(was_ready) for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++)
        if(n->contexts[i] && !n->borrowed[i]) n->api.context_destroy(n->contexts[i]);
    memset(n,0,sizeof *n); n->next_fence_cookie=serial;
}
int lintel_neptune_caps(LintelNeptune *n,uint32_t version,void *out,size_t len) {
    if(!n || !n->ready || !out || version>n->cap_version || len<n->cap_size) return -1;
    memset(out,0,n->cap_size);
    n->api.fill_caps(LINTEL_NEPTUNE_CAPSET,version,out); return 0;
}
int lintel_neptune_context_create(LintelNeptune *n,uint32_t id,const char *name,size_t len) {
    if(!n || !n->ready || !id || id>INT_MAX || len>64 || (!name && len) || context_index(n,id)>=0) return -1;
    unsigned i=0;while(i<LINTEL_NEPTUNE_MAX_CONTEXTS && n->contexts[i]) i++;
    if(i==LINTEL_NEPTUNE_MAX_CONTEXTS) return -1;
    char safe_name[65]={0}; if(len) memcpy(safe_name,name,len);
    int r=n->api.context_create_with_flags(id,LINTEL_NEPTUNE_CAPSET,(uint32_t)len,safe_name);
    if(r) return r;
    n->contexts[i]=id; n->poisoned[i]=0; return 0;
}
int lintel_neptune_context_borrow(LintelNeptune *n,uint32_t id) {
    if(!n || !n->ready || !id || id>INT_MAX || context_index(n,id)>=0) return -1;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++) if(!n->contexts[i]) {
        n->contexts[i]=id; n->borrowed[i]=1; n->poisoned[i]=0; return 0;
    }
    return -1;
}
int lintel_neptune_context_destroy(LintelNeptune *n,uint32_t id) {
    if(!n || !n->ready) return -1;
    int i=context_index(n,id);if(i<0) return -1;
    int borrowed=n->borrowed[i];
    n->contexts[i]=0; n->poisoned[i]=0; n->borrowed[i]=0;
    for(unsigned j=0;j<LINTEL_NEPTUNE_MAX_PENDING;j++) {
        LintelNeptunePending *p=&n->pending[j];
        if(p->state==1 && p->completion.context_id==id) {
            p->completion.status=LINTEL_NEPTUNE_CANCELLED; p->state=2;
        }
    }
    if(!borrowed) n->api.context_destroy(id);
    return 0;
}
int lintel_neptune_submit(LintelNeptune *n,uint32_t id,const void *data,size_t len) {
    if(!n || !n->ready || !data || !len || (len&3) ||
       len>LINTEL_NEPTUNE_MAX_COMMAND_BYTES) return -1;
    int index=context_index(n,id);
    if(index<0 || n->poisoned[index]) return -1;
    void *copy=malloc(len);if(!copy) return -1;
    memcpy(copy,data,len);
    int r=n->api.submit_cmd(copy,(int)id,(int)(len/4));
    free(copy);return r;
}


int lintel_neptune_submit_fenced(LintelNeptune *n,uint32_t id,uint32_t ring,
                                  uint64_t request,const void *data,size_t len) {
    if(!n || !n->ready || !n->api.context_create_fence || !n->api.context_poll ||
       !data || !len || (len&3) || len>LINTEL_NEPTUNE_MAX_COMMAND_BYTES)
        return LINTEL_NEPTUNE_INVALID;
    int context=context_index(n,id);
    if(context<0 || n->poisoned[context] || n->next_fence_cookie==UINT64_MAX)
        return LINTEL_NEPTUNE_INVALID;
    LintelNeptunePending *slot=NULL;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) {
        LintelNeptunePending *p=&n->pending[i];
        /* Request identity belongs to the virtqueue frontend, not the GPU.
         * Do not allow it to alias a waiting or unconsumed terminal request. */
        if(p->state && p->completion.context_id==id && p->completion.request_id==request)
            return LINTEL_NEPTUNE_INVALID;
        if(!p->state && !slot) slot=p;
    }
    if(!slot) return LINTEL_NEPTUNE_BACKPRESSURE;
    int result=lintel_neptune_submit(n,id,data,len);
    if(result) return result;
    uint64_t cookie=++n->next_fence_cookie;
    *slot=(LintelNeptunePending){
        .completion={.context_id=id,.ring_index=ring,.request_id=request,
                     .renderer_cookie=cookie,.status=LINTEL_NEPTUNE_COMPLETED},
        .state=1
    };
    /* Publish bookkeeping before calling: a backend may retire synchronously.
     * Terminal results remain buffered until the frontend explicitly takes one. */
    result=n->api.context_create_fence(id,0,ring,cookie);
    if(result) {
        slot->completion.status=LINTEL_NEPTUNE_FENCE_FAILED; slot->state=2;
        n->poisoned[context]=1;
        return LINTEL_NEPTUNE_ACCEPTED_UNFENCED;
    }
    return 0;
}

int lintel_neptune_signal_fence(LintelNeptune *n,uint32_t id,uint32_t ring,uint64_t cookie) {
    if(!n || !n->ready || !cookie || context_index(n,id)<0) return 0;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) {
        LintelNeptunePending *p=&n->pending[i];
        if(p->state==1 && p->completion.context_id==id &&
           p->completion.ring_index==ring && p->completion.renderer_cookie==cookie) {
            p->completion.status=LINTEL_NEPTUNE_COMPLETED;p->state=2;return 1;
        }
    }
    return 0;
}

int lintel_neptune_take_completion(LintelNeptune *n,LintelNeptuneCompletion *out) {
    if(!n || !n->ready || !out) return 0;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) {
        if(n->pending[i].state==2) {
            *out=n->pending[i].completion;
            n->pending[i]=(LintelNeptunePending){0};return 1;
        }
    }
    return 0;
}

void lintel_neptune_poll(LintelNeptune *n) {
    if(!n || !n->ready || !n->api.context_poll) return;
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++)
        if(n->contexts[i]) n->api.context_poll(n->contexts[i]);
}

void lintel_neptune_virgl_write_context_fence(void *cookie,uint32_t id,uint32_t ring,uint64_t fence) {
    (void)lintel_neptune_signal_fence(cookie,id,ring,fence);
}
