/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "blob_resources.h"
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
_Alignas(4096) static unsigned char ram[8192];
static const struct iovec *retained[100];
static unsigned pins,unpins,creates,unrefs,maps,unmaps,installs,removes,attaches,detaches,destroys;
static int fail_pin,fail_create,fail_map,fail_unmap,fail_install,fail_remove,fail_info,fail_context;
static int null_pin,short_map,misaligned_map;
static uint32_t cache=1;
static char events[2048]; static unsigned nevents;
static void event(char c) { assert(nevents+1<sizeof events); events[nevents++]=c; events[nevents]=0; }
static int pin(void *o,uint64_t a,size_t n,void **p,void **l) {
    (void)o; if(fail_pin && pins+1==(unsigned)fail_pin) return -EFAULT;
    if(a>sizeof ram || n>sizeof ram-a) return -EFAULT;
    *p=null_pin?NULL:ram+a; *l=ram+a; pins++; event('P'); return 0;
}
static void unpin(void *o,void *l) { (void)o; assert(l); unpins++; event('p'); }
static int create(const NbCreateArgs *a) {
    creates++; assert(a->res_handle<100 && a->ctx_id && a->size);
    assert(a->blob_id==0x123456789abcdef0ULL); if(fail_create) return -EIO;
    retained[a->res_handle]=a->iovecs; return 0;
}
static void unref(uint32_t id) {
    if(retained[id]) { assert(retained[id][0].iov_base==ram); assert(retained[id][0].iov_len==4096); }
    retained[id]=NULL; unrefs++; event('R');
}
static void attach(int c,int r) { assert(c>0 && r>0); attaches++; event('A'); }
static void detach(int c,int r) { assert(c>0 && r>0); detaches++; event('D'); }
static int map(uint32_t id,void **p,uint64_t *n) {
    (void)id; maps++; if(fail_map) return -EIO;
    *p=ram+misaligned_map; *n=short_map?1:NB_RESOURCE_LIMIT; event('M'); return 0;
}
static int unmap(uint32_t id) { (void)id; unmaps++; if(fail_unmap) return -EIO; event('U'); return 0; }
static int info(uint32_t id,uint32_t *out) { (void)id; *out=cache; return fail_info?-EIO:0; }
static int context_create(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    assert(id && flags==7 && !len && name); return fail_context?-EIO:0;
}
static void context_destroy(uint32_t id) { assert(id); destroys++; event('C'); }
static int install(void *o,uint64_t off,void *p,uint64_t n,uint32_t i) {
    (void)o; assert(off%4096==0 && p && n && i<=3); installs++;
    if(fail_install) return -EIO;
    event('I'); return 0;
}
static int remove_map(void *o,uint64_t off,uint64_t n) {
    (void)o;(void)off;(void)n; removes++; if(fail_remove) return -EIO; event('X'); return 0;
}
#ifdef NB_TEST_VIRGL
#include <virglrenderer.h>
_Static_assert(NB_MEM_GUEST==VIRGL_RENDERER_BLOB_MEM_GUEST,"guest ABI");
_Static_assert(NB_MEM_HOST3D_GUEST==VIRGL_RENDERER_BLOB_MEM_HOST3D_GUEST,"host/guest ABI");
_Static_assert(NB_MAPPABLE==VIRGL_RENDERER_BLOB_FLAG_USE_MAPPABLE,"flags ABI");
_Static_assert(NB_SHAREABLE==VIRGL_RENDERER_BLOB_FLAG_USE_SHAREABLE,"shareable ABI");
_Static_assert(NB_CROSS_DEVICE==VIRGL_RENDERER_BLOB_FLAG_USE_CROSS_DEVICE,"cross-device ABI");
int virgl_renderer_resource_create_blob(const struct virgl_renderer_resource_create_blob_args *v) {
    NbCreateArgs a={v->res_handle,v->ctx_id,v->blob_mem,v->blob_flags,
                   v->blob_id,v->size,v->iovecs,v->num_iovs};
    return create(&a);
}
void virgl_renderer_resource_unref(uint32_t r) { unref(r); }
void virgl_renderer_ctx_attach_resource(int c,int r) { attach(c,r); }
void virgl_renderer_ctx_detach_resource(int c,int r) { detach(c,r); }
int virgl_renderer_resource_map(uint32_t r,void **p,uint64_t *n) { return map(r,p,n); }
int virgl_renderer_resource_unmap(uint32_t r) { return unmap(r); }
int virgl_renderer_resource_get_map_info(uint32_t r,uint32_t *i) { return info(r,i); }
int virgl_renderer_context_create_with_flags(uint32_t c,uint32_t f,uint32_t n,const char *s) {
    return context_create(c,f,n,s);
}
void virgl_renderer_context_destroy(uint32_t c) { context_destroy(c); }
#endif
static const NbApi api={create,unref,attach,detach,map,unmap,info,context_create,context_destroy};
static const NbMemory memory={NULL,pin,unpin,install,remove_map,NB_TOTAL_LIMIT,4096};
static NbStore *store; static NbToken c,r;
static unsigned tests;
#define CHECK(x) do { assert(x); tests++; } while(0)
static int blob(uint32_t id,NbToken ct,uint32_t mem,uint32_t flags,uint64_t size,
                const NbGuestSpan *sp,uint32_t count,NbToken *out) {
    return nb_create(store,id,ct,mem,flags,0x123456789abcdef0ULL,size,sp,count,out);
}
static void fresh(void) {
    if(store) assert(nb_close(&store)==0);
    memset(retained,0,sizeof retained); pins=unpins=creates=unrefs=maps=unmaps=0;
    installs=removes=attaches=detaches=destroys=0; nevents=0; events[0]=0;
    fail_pin=fail_create=fail_map=fail_unmap=fail_install=fail_remove=fail_info=fail_context=0;
    null_pin=short_map=misaligned_map=0; cache=1;
    #ifdef NB_TEST_VIRGL
    assert(nb_open_virgl(&store,&memory)==0);
#else
    assert(nb_open(&store,&api,&memory)==0);
#endif
    assert(nb_context_create(store,1,&c)==0);
}
int main(void) {
    NbMemory bad=memory; NbApi badapi=api; NbStore *s=NULL; NbToken t,t2,c2; uint32_t mi=99;
    bad.alignment=3; CHECK(nb_open(&s,&api,&bad)==-EINVAL);
    bad=memory; bad.pin=NULL; CHECK(nb_open(&s,&api,&bad)==-EINVAL);
    badapi.detach=NULL; CHECK(nb_open(&s,&badapi,&memory)==-EINVAL);
    CHECK(nb_open(NULL,&api,&memory)==-EINVAL);
    fresh(); CHECK(nb_open(&store,&api,&memory)==-EINVAL);
    CHECK(nb_context_create(store,1,&t)==-EEXIST);
    CHECK(nb_context_create(store,0,&t)==-EINVAL);
    CHECK(nb_context_create(store,UINT32_MAX,&t)==-EINVAL);
    fail_context=1; CHECK(nb_context_create(store,2,&t)==-EIO); fail_context=0;
    NbGuestSpan spans[2]={{0,4096},{4096,4096}};
    CHECK(blob(1,c,1,1,8192,spans,2,&r)==0);
    CHECK(retained[1]!=NULL && retained[1][1].iov_base==ram+4096);
    spans[0].length=1; CHECK(retained[1][0].iov_len==4096); spans[0].length=4096;
    CHECK(blob(1,c,1,1,8192,spans,2,&t)==-EEXIST);
    CHECK(nb_attach(store,c,r)==0); CHECK(nb_attach(store,c,r)==-EEXIST);
    CHECK(nb_detach(store,c,r)==0); CHECK(nb_detach(store,c,r)==-ENOENT);
    CHECK(nb_attach(store,c,r)==0);
    CHECK(nb_map(store,r,0,&mi)==0 && mi==1);
    CHECK(nb_map(store,r,0,&mi)==-EBUSY);
    CHECK(nb_unref(store,r)==0 && pins==unpins);
    CHECK(strstr(events,"XUDRpp")!=NULL); /* revoke, unmap, detach, unref, unpin */
    CHECK(nb_unref(store,r)==-ENOENT); CHECK(nb_map(store,r,0,&mi)==-EINVAL);
    CHECK(blob(1,c,1,1,8192,spans,2,&t)==0 && t!=r);
    CHECK(nb_attach(store,c,r)==-ENOENT); CHECK(nb_unref(store,t)==0);
    fresh();
    CHECK(blob(1,c,1,1,0,spans,2,&r)==-EINVAL);
    CHECK(blob(1,c,1,1,NB_RESOURCE_LIMIT+1,spans,2,&r)==-EINVAL);
    CHECK(blob(1,c,4,1,8192,spans,2,&r)==-EINVAL);
    CHECK(blob(1,c,1,8,8192,spans,2,&r)==-EINVAL);
    CHECK(blob(1,c,1,4,8192,spans,2,&r)==-EINVAL);
    CHECK(blob(1,c,2,1,8192,spans,2,&r)==-EINVAL);
    CHECK(blob(1,c,1,1,8192,NULL,0,&r)==-EINVAL);
    CHECK(blob(1,c,1,1,8192,spans,NB_MAX_IOVS+1,&r)==-EINVAL);
    CHECK(blob(1,c,1,1,8192,NULL,2,&r)==-EINVAL);
    CHECK(blob(1,c+99,2,1,4096,NULL,0,&r)==-EINVAL);
    spans[0]=(NbGuestSpan){UINT64_MAX-1,4096};
    CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EINVAL);
    spans[0]=(NbGuestSpan){0,UINT64_MAX};
    CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EINVAL);
    spans[0]=(NbGuestSpan){0,4095}; CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EINVAL);
    spans[0].length=0; CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EINVAL); spans[0].length=4096;
    CHECK(creates==0 && pins==0);
    fail_pin=2; CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EFAULT && unpins==1 && creates==0);
    fail_pin=0; null_pin=1; CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EFAULT && pins==unpins);
    null_pin=0; fail_create=1; CHECK(blob(1,c,1,1,8192,spans,2,&r)==-EIO && pins==unpins);
    fail_create=0; CHECK(blob(1,c,1,1,8192,spans,2,&r)==0);
    CHECK(nb_map(store,r,1,&mi)==-EINVAL);
    CHECK(nb_map(store,r,UINT64_MAX-4095,&mi)==-EINVAL);
    CHECK(nb_map(store,r,NB_TOTAL_LIMIT-4096,&mi)==-EINVAL);
    fail_info=1; CHECK(nb_map(store,r,0,&mi)==-EIO && maps==0); fail_info=0;
    cache=4; CHECK(nb_map(store,r,0,&mi)==-ENOTSUP && maps==0); cache=1;
    fail_map=1; CHECK(nb_map(store,r,0,&mi)==-EIO && installs==0); fail_map=0;
    short_map=1; CHECK(nb_map(store,r,0,&mi)==-EFAULT && unmaps==1); short_map=0;
    misaligned_map=1; CHECK(nb_map(store,r,0,&mi)==-EFAULT && unmaps==2); misaligned_map=0;
    fail_install=1; CHECK(nb_map(store,r,0,&mi)==-EIO && unmaps==3);
    fail_unmap=1; CHECK(nb_map(store,r,0,&mi)==-EIO);
    CHECK(nb_map(store,r,0,&mi)==-EBUSY);
    CHECK(nb_close(&store)==-EIO && store && pins-unpins==2);
    fail_unmap=0; fail_install=0; CHECK(nb_unmap(store,r)==0);
    CHECK(nb_map(store,r,0,&mi)==0);
    fail_remove=1; unsigned u=unmaps;
    CHECK(nb_unref(store,r)==-EIO && unmaps==u && unrefs==0);
    CHECK(nb_context_destroy(store,c)==-EIO && destroys==0);
    fail_remove=0; fail_unmap=1; CHECK(nb_unref(store,r)==-EIO && removes==3);
    fail_unmap=0; CHECK(nb_unref(store,r)==0 && removes==3 && pins==unpins);
    fresh(); CHECK(blob(1,c,2,1,8192,NULL,0,&r)==0);
    CHECK(blob(2,c,2,1,4096,NULL,0,&t)==0);
    CHECK(nb_map(store,r,4096,&mi)==0);
    CHECK(nb_map(store,t,0,&mi)==0); CHECK(nb_unmap(store,t)==0);
    CHECK(nb_map(store,t,8192,&mi)==-EEXIST);
    CHECK(nb_map(store,t,12288,&mi)==0); CHECK(nb_reset(store)==0);
    CHECK(nb_unref(store,r)==-ENOENT && nb_context_destroy(store,c)==-ENOENT);
    CHECK(nb_context_create(store,1,&c2)==0 && c2!=c);
    CHECK(blob(1,c2,2,0,4096,NULL,0,&r)==0);
    CHECK(nb_map(store,r,0,&mi)==-EINVAL);
    CHECK(nb_attach(store,c,r)==-ENOENT);
    CHECK(nb_context_create(store,2,&c)==0);
    CHECK(nb_attach(store,c,r)==0);
    CHECK(nb_context_destroy(store,c)==0 && unrefs==2);
    CHECK(nb_attach(store,c2,r)==0);
    CHECK(nb_context_destroy(store,c2)==0 && unrefs==3);
    fresh(); CHECK(blob(1,c,2,1,NB_RESOURCE_LIMIT,NULL,0,&r)==0);
    CHECK(blob(2,c,2,1,NB_RESOURCE_LIMIT,NULL,0,&t)==0);
    CHECK(blob(3,c,2,1,4096,NULL,0,&t2)==-ENOSPC);
    CHECK(nb_unref(store,r)==0); CHECK(blob(3,c,2,1,4096,NULL,0,&t2)==0);
    fresh();
    for(unsigned i=0;i<NB_MAX_RESOURCES;i++) CHECK(blob(i+1,c,2,0,1,NULL,0,&t)==0);
    CHECK(blob(99,c,2,0,1,NULL,0,&t)==-ENOSPC);
    for(unsigned i=2;i<=NB_MAX_CONTEXTS;i++) CHECK(nb_context_create(store,i,&t)==0);
    CHECK(nb_context_create(store,99,&t)==-ENOSPC);
    CHECK(nb_attach(store,t,1)==-ENOENT); /* wrong-kind/stale token */
    CHECK(nb_attach(store,t,2)==0); /* context slot 31, resource token 2 */
    CHECK(nb_detach(store,t,2)==0);
    CHECK(nb_reset(store)==0 && unrefs==NB_MAX_RESOURCES && destroys==NB_MAX_CONTEXTS);
    CHECK(nb_close(&store)==0 && !store);
    printf("blob resource regression: %u checks passed\n",tests);
    return 0;
}
