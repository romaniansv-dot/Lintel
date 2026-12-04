/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "blob_resources.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
typedef struct { uint32_t id; NbToken token; } Context;
typedef struct {
    uint32_t id, mem, flags, count;
    NbToken token, creator;
    uint64_t size, offset;
    uint32_t attached; /* bounded context-slot bitset */
    struct iovec *iovs;
    void **leases;
    unsigned pinned;
    int renderer_mapped, aperture_mapped;
} Resource;
struct NbStore {
    NbApi api;
    NbMemory memory;
    Context contexts[NB_MAX_CONTEXTS];
    Resource resources[NB_MAX_RESOURCES];
    uint64_t serial, total;
};
static Context *ctx(NbStore *s, NbToken t) {
    if(s && t) for(unsigned i=0;i<NB_MAX_CONTEXTS;i++)
        if(s->contexts[i].token==t) return &s->contexts[i];
    return NULL;
}
static Resource *res(NbStore *s, NbToken t) {
    if(s && t) for(unsigned i=0;i<NB_MAX_RESOURCES;i++)
        if(s->resources[i].token==t) return &s->resources[i];
    return NULL;
}
static void release(NbStore *s, Resource *r) {
    while(r->pinned) s->memory.unpin(s->memory.opaque,r->leases[--r->pinned]);
    free(r->leases); free(r->iovs);
}
int nb_open(NbStore **out,const NbApi *a,const NbMemory *m) {
    if(!out || *out || !a || !m || !a->create || !a->unref || !a->attach ||
       !a->detach || !a->map || !a->unmap || !a->map_info ||
       !a->context_create || !a->context_destroy || !m->pin || !m->unpin ||
       !m->aperture_install || !m->aperture_remove || !m->aperture_size ||
       !m->alignment || (m->alignment & (m->alignment-1)) ||
       m->aperture_size % m->alignment) return -EINVAL;
    NbStore *s=calloc(1,sizeof *s); if(!s) return -ENOMEM;
    s->api=*a; s->memory=*m; *out=s; return 0;
}
int nb_context_create(NbStore *s,uint32_t id,NbToken *out) {
    return nb_context_create_named(s,id,"",0,out);
}
int nb_context_create_named(NbStore *s,uint32_t id,const char *name,size_t length,NbToken *out) {
    if(!s || !out || !id || id>INT_MAX || length>64 || (length && !name)) return -EINVAL;
    Context *c=NULL;
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) {
        if(s->contexts[i].id==id) return -EEXIST;
        if(!s->contexts[i].id && !c) c=&s->contexts[i];
    }
    if(!c) return -ENOSPC;
    if(s->serial==UINT64_MAX) return -EOVERFLOW;
    char safe[65]={0}; if(length) memcpy(safe,name,length);
    int e=s->api.context_create(id,7,(uint32_t)length,safe); if(e) return e;
    *c=(Context){id,++s->serial}; *out=c->token; return 0;
}
int nb_create(NbStore *s,uint32_t id,NbToken context,uint32_t mem,
              uint32_t flags,uint64_t blob_id,uint64_t size,
              const NbGuestSpan *spans,uint32_t count,NbToken *out) {
    Context *c=ctx(s,context);
    if(!c || !out || !id || id>INT_MAX || !size || size>NB_RESOURCE_LIMIT ||
       count>NB_MAX_IOVS || (count && !spans) || mem<1 || mem>3 ||
       (flags & ~7u) || ((flags & NB_CROSS_DEVICE) && !(flags & NB_SHAREABLE)) ||
       (mem==NB_MEM_HOST3D ? count!=0 : count==0)) return -EINVAL;
    Resource *slot=NULL;
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) {
        if(s->resources[i].id==id) return -EEXIST;
        if(!s->resources[i].id && !slot) slot=&s->resources[i];
    }
    if(!slot || size>NB_TOTAL_LIMIT-s->total) return -ENOSPC;
    if(s->serial==UINT64_MAX) return -EOVERFLOW;
    uint64_t sum=0;
    for(uint32_t i=0;i<count;i++) {
        uint64_t n=spans[i].length;
        if(!n || n>SIZE_MAX || n>size-sum || spans[i].address>UINT64_MAX-n)
            return -EINVAL;
        sum+=n;
    }
    if(count && sum!=size) return -EINVAL;
    Resource r={.id=id,.mem=mem,.flags=flags,.count=count,.creator=context,.size=size};
    if(count) {
        r.iovs=calloc(count,sizeof *r.iovs); r.leases=calloc(count,sizeof *r.leases);
        if(!r.iovs || !r.leases) { release(s,&r); return -ENOMEM; }
    }
    for(uint32_t i=0;i<count;i++) {
        void *p=NULL,*lease=NULL;
        int e=s->memory.pin(s->memory.opaque,spans[i].address,
                            (size_t)spans[i].length,&p,&lease);
        if(e) { release(s,&r); return e; }
        r.leases[r.pinned++]=lease;
        if(!p || spans[i].length>UINTPTR_MAX-(uintptr_t)p) {
            release(s,&r); return -EFAULT;
        }
        r.iovs[i]=(struct iovec){p,(size_t)spans[i].length};
    }
    NbCreateArgs args={id,c->id,mem,flags,blob_id,size,r.iovs,count};
    int e=s->api.create(&args);
    if(e) { release(s,&r); return e; }
    r.token=++s->serial; *slot=r; s->total+=size; *out=r.token; return 0;
}
int nb_attach(NbStore *s,NbToken ct,NbToken rt) {
    Context *c=ctx(s,ct); Resource *r=res(s,rt);
    if(!c || !r) return -ENOENT;
    uint32_t bit=UINT32_C(1)<<(unsigned)(c-s->contexts);
    if(r->attached & bit) return -EEXIST;
    s->api.attach((int)c->id,(int)r->id); r->attached|=bit; return 0;
}
int nb_detach(NbStore *s,NbToken ct,NbToken rt) {
    Context *c=ctx(s,ct); Resource *r=res(s,rt);
    if(!c || !r) return -ENOENT;
    uint32_t bit=UINT32_C(1)<<(unsigned)(c-s->contexts);
    if(!(r->attached & bit)) return -ENOENT;
    s->api.detach((int)c->id,(int)r->id); r->attached&=~bit; return 0;
}
int nb_unmap(NbStore *s,NbToken rt) {
    Resource *r=res(s,rt); if(!r) return -ENOENT;
    if(!r->renderer_mapped) return -ENOENT;
    if(r->aperture_mapped) {
        int e=s->memory.aperture_remove(s->memory.opaque,r->offset,r->size);
        if(e) return e;
        r->aperture_mapped=0;
    }
    int e=s->api.unmap(r->id); if(e) return e;
    r->renderer_mapped=0; r->offset=0; return 0;
}
int nb_visit_shareable(NbStore *s,NbToken rt,
                       int (*visit)(void *,const void *,uint64_t),
                       void *opaque,int *cleanup_failed) {
    if(cleanup_failed) *cleanup_failed=0;
    Resource *r=res(s,rt);
    if(!r || !visit) return -EINVAL;
    if(r->mem!=NB_MEM_HOST3D || !(r->flags&NB_SHAREABLE)) return -EPERM;
    if(r->renderer_mapped) return -EBUSY;
    void *p=NULL;
    uint64_t length=0;
    int e=s->api.map(r->id,&p,&length);
    if(e) return e;
    if(!p || p==MAP_FAILED || length<r->size ||
       r->size>UINTPTR_MAX-(uintptr_t)p) e=-EFAULT;
    else e=visit(opaque,p,r->size);
    int unmap_error=s->api.unmap(r->id);
    if(unmap_error) {
        /* Preserve ownership so nb_unmap/reset can retry. There is no
         * guest-aperture mapping for this temporary presentation map. */
        r->renderer_mapped=1;
        r->aperture_mapped=0;
        r->offset=0;
        if(cleanup_failed) *cleanup_failed=1;
        return unmap_error;
    }
    return e;
}
int nb_map(NbStore *s,NbToken rt,uint64_t offset,uint32_t *out) {
    Resource *r=res(s,rt); if(!r || !out) return -EINVAL;
    if(r->renderer_mapped) return -EBUSY;
    if(!(r->flags & NB_MAPPABLE) || offset%s->memory.alignment ||
       r->size%s->memory.alignment || offset>s->memory.aperture_size ||
       r->size>s->memory.aperture_size-offset) return -EINVAL;
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) {
        Resource *q=&s->resources[i];
        if(q->renderer_mapped && offset<q->offset+q->size && q->offset<offset+r->size)
            return -EEXIST;
    }
    uint32_t info=0;
    int e=s->api.map_info(r->id,&info); if(e) return e;
    if(info>3) return -ENOTSUP;
    void *p=NULL; uint64_t length=0;
    e=s->api.map(r->id,&p,&length); if(e) return e;
    r->renderer_mapped=1; r->offset=offset;
    if(!p || (uintptr_t)p%s->memory.alignment || length<r->size ||
       r->size>UINTPTR_MAX-(uintptr_t)p) e=-EFAULT;
    else e=s->memory.aperture_install(s->memory.opaque,offset,p,r->size,info);
    if(e) {
        /* If rollback fails keep the resource quarantined, with pins and
         * aperture reservation intact. unmap/unref/reset can retry cleanup. */
        int cleanup=nb_unmap(s,rt); return cleanup ? cleanup : e;
    }
    r->aperture_mapped=1; *out=info; return 0;
}
int nb_unref(NbStore *s,NbToken rt) {
    Resource *r=res(s,rt); if(!r) return -ENOENT;
    if(r->renderer_mapped) { int e=nb_unmap(s,rt); if(e) return e; }
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++)
        if(r->attached & (UINT32_C(1)<<i))
            s->api.detach((int)s->contexts[i].id,(int)r->id);
    s->api.unref(r->id); /* renderer may retain/dereference iov metadata here */
    release(s,r); s->total-=r->size; memset(r,0,sizeof *r); return 0;
}
int nb_context_destroy(NbStore *s,NbToken ct) {
    Context *c=ctx(s,ct); if(!c) return -ENOENT;
    /* Creator-owned blobs cannot outlive their context. Other contexts'
     * resources are detached, not destroyed. Cleanup errors preserve context. */
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) {
        Resource *r=&s->resources[i];
        if(r->token && r->creator==ct) {
            int e=nb_unref(s,r->token); if(e) return e;
        }
    }
    unsigned index=(unsigned)(c-s->contexts);
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) {
        Resource *r=&s->resources[i];
        if(r->attached & (UINT32_C(1)<<index)) (void)nb_detach(s,ct,r->token);
    }
    s->api.context_destroy(c->id); memset(c,0,sizeof *c); return 0;
}
int nb_reset(NbStore *s) {
    if(!s) return -EINVAL;
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) if(s->resources[i].token) {
        int e=nb_unref(s,s->resources[i].token); if(e) return e;
    }
    for(unsigned i=0;i<NB_MAX_CONTEXTS;i++) if(s->contexts[i].token) {
        int e=nb_context_destroy(s,s->contexts[i].token); if(e) return e;
    }
    return 0; /* serial intentionally never recycled across reset */
}
int nb_close(NbStore **s) {
    if(!s || !*s) return -EINVAL;
    int e=nb_reset(*s); if(e) return e;
    free(*s); *s=NULL; return 0;
}
