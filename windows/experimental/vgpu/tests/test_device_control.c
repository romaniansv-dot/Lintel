/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "device_control.h"
#include "blob_window.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned checks,creates,destroys,unrefs,pins,unpins,submits,maps,attaches,detaches;
#define CHECK(x) do {checks++;if(!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);abort();}} while(0)
static LintelGpuAperture aperture;
static uint8_t *ram,*mapping;
static uint8_t live[64],quiet[64],stopped[64];
static int fail_stop,fail_quiet,fail_resume,fail_unmap,fail_create,fail_context,fail_fence,short_map;
static unsigned resumes;
static unsigned presents,blanks;
static LintelGpuScanout presented_scanout;
static uint8_t presented_first[8];
static int fail_present;
static uint64_t cookie;
static const struct iovec *retained;
static void caps(uint32_t id,uint32_t *v,uint32_t *s) {CHECK(id==7);*v=1;*s=8;}
static void fill(uint32_t id,uint32_t v,void *p) {CHECK(id==7 && v<=1);memset(p,0xab,8);}
static int ctx_create(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    CHECK(id<64 && flags==7 && len==4 && !memcmp(name,"test",4));
    if(fail_context) return 55;
    CHECK(!live[id]);live[id]=1;quiet[id]=1;stopped[id]=0;creates++;return 0;
}
static void ctx_destroy(uint32_t id) {CHECK(live[id] && quiet[id]);live[id]=0;destroys++;}
static int submit(void *p,int id,int count) {CHECK(p && count==1 && live[id] && !stopped[id]);quiet[id]=0;submits++;return 0;}
static int fence(uint32_t id,uint32_t flags,uint32_t ring,uint64_t value) {
    CHECK(live[id] && flags==0 && ring==2);cookie=value;return fail_fence?44:0;
}
static void poll(uint32_t id) {CHECK(live[id]);}
static int suspend(void *p,uint32_t id) {
    CHECK(p==ram && live[id]);stopped[id]=1;
    return fail_stop ? 32 : 0;
}
static int drain(void *p,uint32_t id) {
    CHECK(p==ram && live[id]);
    for(unsigned i=0;i<64;i++) CHECK(!live[i] || stopped[i]);
    if(fail_quiet) return 33;
    quiet[id]=1;return 0;
}
static int resume(void *p,uint32_t id) {
    CHECK(p==ram && live[id] && quiet[id] && stopped[id]);resumes++;
    quiet[id]=0;stopped[id]=0; /* A failed resume may still have restarted work. */
    if(fail_resume==(int)id) return 77;
    return 0;
}
static void all_quiet(void) {for(unsigned i=0;i<64;i++) CHECK(!live[i] || quiet[i]);}
static int present_blob(void *p,const LintelGpuScanout *s,const uint8_t *pixels,uint64_t size) {
    CHECK(p==ram && s);
    all_quiet();
    for(unsigned i=0;i<64;i++) CHECK(!live[i] || stopped[i]);
    if(!pixels) {CHECK(size==0);blanks++;return fail_present?-88:0;}
    CHECK(size>=((uint64_t)(s->height-1)*s->strides[0]+(uint64_t)s->width*4+s->offsets[0]));
    presented_scanout=*s;
    memcpy(presented_first,pixels+s->offsets[0],sizeof presented_first);
    presents++;
    return fail_present?-88:0;
}
static int create(const NbCreateArgs *a) {
    CHECK(a->ctx_id==17 && live[17] && a->size==4096 && a->blob_id==0x1122334455667788ULL);
    if(fail_create) return 22;
    retained=a->num_iovs?a->iovecs:NULL;
    if(retained) CHECK(a->num_iovs==2 && retained[0].iov_len==2048 && retained[1].iov_base==ram+2048);
    return 0;
}
static void unref(uint32_t id) {
    CHECK(id>0);all_quiet();
    if(retained) CHECK(retained[0].iov_base==ram && retained[1].iov_len==2048 && pins>unpins);
    retained=NULL;unrefs++;
}
static void attach(int c,int r) {CHECK(live[c] && r>0);attaches++;}
static void detach(int c,int r) {CHECK(live[c] && r>0);all_quiet();detaches++;}
static int map(uint32_t id,void **p,uint64_t *size) {CHECK(id>0);*p=mapping;*size=short_map?1:4096;maps++;return 0;}
static int unmap(uint32_t id) {
    CHECK(id>0 && lintel_aperture_read(&aperture,0,1)==UINT64_MAX);all_quiet();return fail_unmap?66:0;
}
static int info(uint32_t id,uint32_t *p) {CHECK(id>0);*p=3;return 0;}
static int pin(void *p,uint64_t a,size_t n,void **out,void **lease) {
    CHECK(p==ram);if(a>4096 || n>4096-a) return -EFAULT;
    *out=ram+a;*lease=ram+a;pins++;return 0;
}
static void unpin(void *p,void *lease) {CHECK(p==ram && lease);all_quiet();unpins++;}
#ifdef LINTEL_TEST_VIRGL
/* Mock only the native library exports. The real adapter, controller, bridge,
 * resource store and window run unchanged against these entry points. */
#include <virglrenderer.h>
void virgl_renderer_get_cap_set(uint32_t i,uint32_t *v,uint32_t *s) {caps(i,v,s);}
void virgl_renderer_fill_caps(uint32_t i,uint32_t v,void *p) {fill(i,v,p);}
int virgl_renderer_context_create_with_flags(uint32_t i,uint32_t f,uint32_t n,const char *p) {return ctx_create(i,f,n,p);}
void virgl_renderer_context_destroy(uint32_t i) {ctx_destroy(i);}
int virgl_renderer_submit_cmd(void *p,int i,int n) {return submit(p,i,n);}
int virgl_renderer_context_create_fence(uint32_t i,uint32_t f,uint32_t r,uint64_t x) {return fence(i,f,r,x);}
void virgl_renderer_context_poll(uint32_t i) {poll(i);}
int virgl_renderer_resource_create_blob(const struct virgl_renderer_resource_create_blob_args *a) {
    NbCreateArgs b={a->res_handle,a->ctx_id,a->blob_mem,a->blob_flags,a->blob_id,a->size,a->iovecs,a->num_iovs};
    return create(&b);
}
void virgl_renderer_resource_unref(uint32_t i) {unref(i);}
void virgl_renderer_ctx_attach_resource(int c,int i) {attach(c,i);}
void virgl_renderer_ctx_detach_resource(int c,int i) {detach(c,i);}
int virgl_renderer_resource_map(uint32_t i,void **p,uint64_t *n) {return map(i,p,n);}
int virgl_renderer_resource_unmap(uint32_t i) {return unmap(i);}
int virgl_renderer_resource_get_map_info(uint32_t i,uint32_t *p) {return info(i,p);}
#endif
static void w32(uint8_t *p,uint32_t v) {for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8));}
static void w64(uint8_t *p,uint64_t v) {w32(p,(uint32_t)v);w32(p+4,(uint32_t)(v>>32));}
static uint32_t r32(const uint8_t *p) {return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint8_t q[512],a[128];static uint64_t ticket=100;
static void packet(uint32_t op,uint32_t ctx) {memset(q,0,sizeof q);w32(q,op);w32(q+16,ctx);}
static size_t run(LintelDeviceControl *c,size_t n) {return lintel_device_execute(c,++ticket,q,n,a,sizeof a);}
static void result(LintelDeviceControl *c,size_t n,uint32_t expected) {CHECK(run(c,n)==24 && r32(a)==expected);}
static void make_context(void) {packet(0x200,17);w32(q+24,4);w32(q+28,7);memcpy(q+32,"test",4);}
static void make_blob(uint32_t id,int guest) {
    packet(0x10c,17);w32(q+24,id);w32(q+28,guest?3:2);w32(q+32,1);w32(q+36,guest?2:0);
    w64(q+40,0x1122334455667788ULL);w64(q+48,4096);
    if(guest) {w64(q+56,0);w32(q+64,2048);w64(q+72,2048);w32(q+80,2048);}
}
static void make_submit(void) {packet(0x207,17);w32(q+4,3);q[20]=2;w64(q+8,987);w32(q+24,4);w32(q+32,0x42);}
static void make_share_blob(uint32_t id) {
    packet(0x10c,17);w32(q+24,id);w32(q+28,NB_MEM_HOST3D);
    w32(q+32,NB_SHAREABLE);w32(q+36,0);
    w64(q+40,0x1122334455667788ULL);w64(q+48,4096);
}
static void make_set_scanout(uint32_t id) {
    packet(0x10d,0);w32(q+32,16);w32(q+36,16);
    w32(q+40,0);w32(q+44,id);
    w32(q+48,16);w32(q+52,16);w32(q+56,2);w32(q+64,64);
}
static void make_flush(uint32_t id) {
    packet(0x104,0);w32(q+32,16);w32(q+36,16);w32(q+40,id);
}
int main(void) {
    ram=aligned_alloc(4096,4096);mapping=aligned_alloc(4096,4096);CHECK(ram && mapping);
    LintelBlobWindow window={0};NbMemory memory={0};LintelDeviceControl *c=NULL;
    CHECK(!lintel_aperture_init(&aperture,1024*1024));
    CHECK(!lintel_blob_window_memory(&window,&aperture,ram,pin,unpin,&memory));
    LintelNeptuneApi bridge={caps,fill,ctx_create,ctx_destroy,submit,fence,poll};
    NbApi blobs={create,unref,attach,detach,map,unmap,info,ctx_create,ctx_destroy};
    LintelDeviceHost host={.opaque=ram,.suspend_context=suspend,.drain_context=drain,
        .resume_context=resume,.present_blob=present_blob},missing={0},
        missing_resume={.opaque=ram,.suspend_context=suspend,.drain_context=drain};
    CHECK(lintel_device_open(&c,&bridge,&blobs,&memory,&missing_resume)==-EINVAL && !c);
    CHECK(lintel_device_open(&c,&bridge,&blobs,&memory,&missing)==-EINVAL && !c);
#ifdef LINTEL_TEST_VIRGL
    CHECK(lintel_device_open_virgl(&c,&memory,&missing)==-EINVAL && !c);
    CHECK(!lintel_device_open_virgl(&c,&memory,&host));
#else
    CHECK(!lintel_device_open(&c,&bridge,&blobs,&memory,&host));
#endif
    packet(0x108,0);CHECK(run(c,32)==40 && r32(a)==0x1102 && r32(a+24)==7);
    q[28]=1;result(c,32,0x1205);q[28]=0;
    packet(0x109,0);w32(q+24,7);w32(q+28,1);CHECK(run(c,32)==32 && r32(a)==0x1103 && a[24]==0xab);
    make_context();fail_context=1;result(c,96,0x1200);CHECK(!creates);fail_context=0;
    make_context();result(c,95,0x1205);result(c,97,0x1205);result(c,96,0x1100);CHECK(creates==1);
    make_context();result(c,96,0x1205);
    packet(0x101,0);w32(q+24,3);result(c,40,0x1205); /* no independent 2D namespace */
    make_blob(3,1);fail_create=1;result(c,88,0x1200);CHECK(pins==2 && unpins==2);fail_create=0;
    make_blob(3,1);q[68]=1;result(c,88,0x1205);q[68]=0;
    w64(q+56,UINT64_MAX-4);result(c,88,0x1200);CHECK(pins==2);
    make_blob(3,1);result(c,87,0x1205);w32(q+36,UINT32_MAX);result(c,88,0x1205);
    make_blob(3,1);result(c,88,0x1100);CHECK(pins==4 && unpins==2);
    memset(q,0xcc,sizeof q);CHECK(retained && retained[0].iov_len==2048); /* metadata not request-backed */
    make_blob(3,0);result(c,56,0x1205);
    packet(0x202,17);w32(q+24,3);result(c,32,0x1100);CHECK(attaches==1);
    packet(0x203,17);w32(q+24,3);result(c,32,0x1100);CHECK(detaches==1 && resumes==1 && !quiet[17]);
    packet(0x208,0);w32(q+24,3);CHECK(lintel_device_execute(c,++ticket,q,40,a,31)==0 && maps==0);
    w64(q+32,UINT64_MAX);result(c,40,0x1205);CHECK(maps==0);
    w64(q+32,0);CHECK(run(c,40)==32 && r32(a)==0x1106 && r32(a+24)==3 && r32(a+28)==0 && resumes==2 && !quiet[17]);
    lintel_aperture_write(&aperture,0,0x12345678,4);CHECK(mapping[0]==0x78);
    make_submit();q[28]=1;result(c,36,0x1205);q[28]=0;
    q[21]=1;result(c,36,0x1205);q[21]=0;w32(q+24,8);result(c,36,0x1205);w32(q+24,4);
    CHECK(run(c,36)==LINTEL_NPT_DEFERRED && submits==1);uint64_t pending_ticket=ticket,old=cookie,t;
    CHECK(!lintel_device_take_response(c,&t,a));
    CHECK(!lintel_device_signal_fence(c,18,2,old));CHECK(!lintel_device_signal_fence(c,17,1,old));
    CHECK(lintel_device_execute(c,pending_ticket,q,36,a,sizeof a)==24 && r32(a)==0x1205 && submits==1);
    CHECK(lintel_device_signal_fence(c,17,2,old));CHECK(!lintel_device_signal_fence(c,17,2,old));
    CHECK(lintel_device_take_response(c,&t,a) && t==pending_ticket && r32(a)==0x1100 && a[20]==2 && r32(a+8)==987);
    CHECK(!lintel_device_take_response(c,&t,a));
    /* Completion above is deliberately NOT treated as CPU/GPU quiescence. */
    fail_stop=1;CHECK(lintel_device_reset(c)==32 && destroys==0 && unrefs==0);fail_stop=0;
    fail_quiet=1;CHECK(lintel_device_reset(c)==33 && destroys==0 && unrefs==0 && unpins==2);
    CHECK(lintel_aperture_read(&aperture,0,4)==0x12345678);
    make_submit();result(c,36,0x1200);CHECK(submits==1);
    CHECK(lintel_device_close(&c)==33 && c && destroys==0);
    fail_quiet=0;fail_unmap=1;CHECK(lintel_device_reset(c)==66 && destroys==0 && unrefs==0 && unpins==2);
    CHECK(lintel_aperture_read(&aperture,0,1)==UINT64_MAX);
    fail_unmap=0;CHECK(!lintel_device_reset(c) && destroys==1 && unrefs==1 && unpins==4);
    CHECK(!lintel_device_signal_fence(c,17,2,old));CHECK(!lintel_device_take_response(c,&t,a));
    make_context();result(c,96,0x1100);CHECK(creates==2);
    make_blob(3,0);result(c,56,0x1100);
    packet(0x102,17);w32(q+24,3);result(c,32,0x1205); /* resource_unref header ctx must be zero */
    make_submit();CHECK(run(c,36)==LINTEL_NPT_DEFERRED && cookie>old);
    CHECK(!lintel_device_signal_fence(c,17,2,old));
    packet(0x201,17);result(c,24,0x1100);CHECK(destroys==2 && unrefs==2);
    CHECK(lintel_device_take_response(c,&t,a) && r32(a)==0x1200); /* cancelled submission */
    make_context();result(c,96,0x1100);
    make_blob(3,0);result(c,56,0x1100);
    packet(0x208,0);w32(q+24,3);CHECK(run(c,40)==32 && r32(a)==0x1106);
    packet(0x209,0);w32(q+24,3);result(c,32,0x1100);
    packet(0x102,0);w32(q+24,3);result(c,32,0x1100);CHECK(unrefs==3);
    packet(0x208,0);w32(q+24,3);result(c,40,0x1205); /* stale wire resource ID */
    make_blob(3,0);result(c,56,0x1100); /* fresh internal token for reused ID */
    packet(0x208,0);w32(q+24,3);short_map=fail_unmap=1;
    result(c,40,0x1200);CHECK(lintel_aperture_read(&aperture,0,1)==UINT64_MAX);
    CHECK(lintel_device_close(&c)==66 && c && unrefs==3 && destroys==2);
    short_map=fail_unmap=0;CHECK(!lintel_device_reset(c) && unrefs==4 && destroys==3);
    make_context();result(c,96,0x1100);
    make_blob(3,0);result(c,56,0x1100);
    packet(0x208,0);w32(q+24,3);fail_resume=17;
    result(c,40,0x1200);CHECK(lintel_device_is_blocked(c) && live[17] && !quiet[17]);
    make_submit();result(c,36,0x1200); /* failed resume quarantines the device */
    fail_resume=0;CHECK(!lintel_device_reset(c) && unrefs==5 && destroys==4);
    make_context();result(c,96,0x1100);
    make_submit();fail_fence=1;CHECK(run(c,36)==LINTEL_NPT_DEFERRED);
    CHECK(lintel_device_take_response(c,&t,a) && r32(a)==0x1200);fail_fence=0;
    make_submit();result(c,36,0x1200); /* poisoned until reset, never double-submit */
    CHECK(!lintel_device_close(&c) && !c && destroys==5 && creates==5);
    /* Borrowing forgets bridge state without destroying the external owner. */
    LintelNeptune n={0};CHECK(!lintel_neptune_open(&n,&bridge));
    live[17]=1;quiet[17]=1;
    CHECK(!lintel_neptune_context_borrow(&n,17));
    CHECK(lintel_neptune_context_borrow(&n,17));
    CHECK(!lintel_neptune_context_destroy(&n,17) && live[17] && destroys==5);
    CHECK(!lintel_neptune_context_borrow(&n,17));
    lintel_neptune_close(&n);CHECK(live[17] && destroys==5);ctx_destroy(17);
    CHECK(!lintel_neptune_open(&n,&bridge));
    CHECK(!lintel_neptune_context_create(&n,17,"test",4));
    lintel_neptune_close(&n);CHECK(!live[17] && destroys==7);
    /* On a partial multi-context resume failure, retry reset must quiesce even
     * the already-resumed context before releasing shared resource storage. */
    CHECK(!lintel_device_open(&c,&bridge,&blobs,&memory,&host));
    make_context();result(c,96,0x1100);
    make_context();w32(q+16,18);result(c,96,0x1100);
    make_blob(3,0);result(c,56,0x1100);
    packet(0x208,0);w32(q+24,3);fail_resume=18;
    result(c,40,0x1200);CHECK(lintel_device_is_blocked(c) && !quiet[17] && !quiet[18]);
    fail_resume=0;CHECK(!lintel_device_reset(c) && !live[17] && !live[18]);
    CHECK(!lintel_device_close(&c) && !c);
    CHECK(!lintel_device_open(&c,&bridge,&blobs,&memory,&host));
    make_context();result(c,96,0x1100);
    make_share_blob(9);result(c,56,0x1100);
    make_set_scanout(9);result(c,96,0x1100);
    make_set_scanout(9);w32(q+56,28);result(c,96,0x1200); /* unsupported format */
    make_set_scanout(9);w32(q+64,32);result(c,96,0x1200); /* short row */
    make_set_scanout(9);w32(q+80,UINT32_MAX);result(c,96,0x1200); /* out of range */
    make_set_scanout(9);w32(q+80,0);
    for(unsigned i=0;i<16*16*4;i++) mapping[i]=(uint8_t)i;
    make_flush(9);result(c,48,0x1100);
    CHECK(presents==1 && presented_scanout.resource_id==9 &&
          presented_scanout.format==2 && presented_scanout.strides[0]==64);
    CHECK(presented_first[0]==0 && presented_first[1]==1 &&
          presented_first[2]==2 && presented_first[3]==3);
    unsigned resumes_before=resumes;
    fail_present=1;make_flush(9);result(c,48,0x1200);
    CHECK(!lintel_device_is_blocked(c) && !stopped[17] && resumes==resumes_before+1);
    fail_present=0;
    make_flush(8);result(c,48,0x1200);CHECK(presents==2);
    fail_unmap=1;make_flush(9);result(c,48,0x1200);
    CHECK(lintel_device_is_blocked(c) && stopped[17]);
    fail_unmap=0;CHECK(!lintel_device_reset(c) && !live[17]);
    CHECK(blanks==1); /* reset blanked scanout before releasing its blob */
    CHECK(!lintel_device_close(&c) && !c);
    free(ram);free(mapping);
    printf("PASS: %u unified device checks (real store/bridge/decoder/window, mock backend)\n",checks);
    return 0;
}
