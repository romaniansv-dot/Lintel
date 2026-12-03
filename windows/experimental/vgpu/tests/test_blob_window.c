/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "blob_window.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static LintelGpuAperture aperture;
static uint8_t *host,*guest;
static unsigned pins,unpins,unrefs,cases;
static int fail_unmap,readonly_ram;
static const struct iovec *retained;
static int pin(void *opaque,uint64_t address,size_t size,void **out,void **lease) {
    assert(opaque==guest);
    if(readonly_ram || address>4096 || size>4096-address) return -EFAULT;
    *out=guest+address;*lease=(void *)(uintptr_t)(address+1);pins++;return 0;
}
static void unpin(void *opaque,void *lease) {assert(opaque==guest && lease);unpins++;}
static int create(const NbCreateArgs *a) {
    assert(a->ctx_id==17 && a->size==4096);
    if(a->blob_mem==NB_MEM_GUEST) {assert(a->num_iovs==2);retained=a->iovecs;}
    return 0;
}
static void unref(uint32_t id) {
    if(id==3) {assert(retained && retained[0].iov_base==guest && retained[1].iov_len==2048);assert(pins>unpins);}
    unrefs++;
}
static int create_context(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    assert(id==17 && flags==7 && len==0 && name);return 0;
}
static void destroy_context(uint32_t id) {assert(id==17);}
static void attach(int ctx,int id) {assert(ctx==17 && id>0);}
static void detach(int ctx,int id) {assert(ctx==17 && id>0);}
static int map(uint32_t id,void **p,uint64_t *length) {
    *p=host+(id==2?4096:0);*length=4096;return 0;
}
static int unmap(uint32_t id) {
    /* CPU access is revoked BEFORE any backend unmap is attempted, including
     * when the backend fails and the store must quarantine the resource. */
    assert(lintel_aperture_read(&aperture,id==2?4096:0,1)==UINT64_MAX);
    return fail_unmap?37:0;
}
static int info(uint32_t id,uint32_t *out) {(void)id;*out=3;return 0;}
int main(void) {
    host=aligned_alloc(4096,8192);guest=aligned_alloc(4096,4096);assert(host && guest);
    memset(host,0,8192);memset(guest,0,4096);
    LintelBlobWindow window={0};NbMemory memory={0};NbStore *store=NULL;NbToken context=0,one=0,two=0,three=0;
    assert(!lintel_aperture_init(&aperture,1024*1024));
    assert(lintel_blob_window_memory(&window,&aperture,guest,NULL,unpin,&memory)==-EINVAL);cases++;
    assert(!lintel_blob_window_memory(&window,&aperture,guest,pin,unpin,&memory));cases++;
    assert(lintel_blob_window_memory(&window,&aperture,guest,pin,unpin,&memory)==-EINVAL);cases++;
    NbApi api={.create=create,.unref=unref,.attach=attach,.detach=detach,.map=map,
        .unmap=unmap,.map_info=info,.context_create=create_context,.context_destroy=destroy_context};
    assert(!nb_open(&store,&api,&memory) && !nb_context_create(store,17,&context));cases++;
    assert(!nb_create(store,1,context,NB_MEM_HOST3D,NB_MAPPABLE,0,4096,NULL,0,&one));
    uint32_t map_info=0;assert(!nb_map(store,one,0,&map_info) && map_info==3);cases++;
    lintel_aperture_write(&aperture,0,0x12345678,4);
    assert(host[0]==0x78 && host[3]==0x12);host[4]=0x4a;
    assert(lintel_aperture_read(&aperture,4,1)==0x4a);cases++;
    assert(!nb_create(store,2,context,NB_MEM_HOST3D,NB_MAPPABLE,0,4096,NULL,0,&two));
    assert(nb_map(store,two,0,&map_info)==-EEXIST && !nb_map(store,two,4096,&map_info));cases++;
    assert(!nb_attach(store,context,one) && !nb_detach(store,context,one));cases++;
    fail_unmap=1;assert(nb_unref(store,one)==37 && unrefs==0);
    assert(lintel_aperture_read(&aperture,0,1)==UINT64_MAX);cases++;
    assert(nb_map(store,one,8192,&map_info)==-EBUSY);cases++;
    fail_unmap=0;assert(!nb_unref(store,one) && unrefs==1);cases++;
    NbToken replacement=0;
    assert(!nb_create(store,1,context,NB_MEM_HOST3D,NB_MAPPABLE,0,4096,NULL,0,&replacement));
    assert(replacement!=one && !nb_map(store,replacement,0,&map_info) && nb_unref(store,one)==-ENOENT);
    assert(lintel_aperture_read(&aperture,0,4)==0x12345678);cases++;
    NbGuestSpan spans[2]={{0,2048},{2048,2048}};
    readonly_ram=1;assert(nb_create(store,3,context,NB_MEM_GUEST,0,0,4096,spans,2,&three)==-EFAULT && pins==0);cases++;
    readonly_ram=0;assert(!nb_create(store,3,context,NB_MEM_GUEST,0,0,4096,spans,2,&three) && pins==2);
    assert(!nb_unref(store,three) && unpins==2);cases++;
    fail_unmap=1;assert(nb_close(&store)==37 && store!=NULL);
    assert(lintel_aperture_read(&aperture,0,1)==UINT64_MAX);cases++;
    fail_unmap=0;assert(!nb_close(&store) && !store);
    assert(lintel_aperture_read(&aperture,4096,1)==UINT64_MAX);cases++;
    assert(!window.maps[0].active && !window.maps[1].active);free(host);free(guest);
    printf("PASS: %u blob-to-aperture integration cases (mock renderer, real lifetime/window code)\n",cases);
    return 0;
}
