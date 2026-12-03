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
    memset(n,0,sizeof *n); n->api=*api;
    n->api.get_cap_set(LINTEL_NEPTUNE_CAPSET,&n->cap_version,&n->cap_size);
    if(!n->cap_size || n->cap_size>LINTEL_NEPTUNE_MAX_CAP_BYTES) { memset(n,0,sizeof *n); return -1; }
    n->ready=1; return 0;
}
void lintel_neptune_close(LintelNeptune *n) {
    if(!n) return;
    if(n->ready) for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++)
        if(n->contexts[i]) n->api.context_destroy(n->contexts[i]);
    memset(n,0,sizeof *n);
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
    n->contexts[i]=id; return 0;
}
int lintel_neptune_context_destroy(LintelNeptune *n,uint32_t id) {
    if(!n || !n->ready) return -1;
    int i=context_index(n,id);if(i<0) return -1;
    n->api.context_destroy(id);n->contexts[i]=0;return 0;
}
int lintel_neptune_submit(LintelNeptune *n,uint32_t id,const void *data,size_t len) {
    if(!n || !n->ready || context_index(n,id)<0 || !data || !len ||
       (len&3) || len>LINTEL_NEPTUNE_MAX_COMMAND_BYTES) return -1;
    void *copy=malloc(len);if(!copy) return -1;
    memcpy(copy,data,len);
    int r=n->api.submit_cmd(copy,(int)id,(int)(len/4));
    free(copy);return r;
}
