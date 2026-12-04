/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vgpu.h"
#include "fence_mailbox.h"
#include "virgl_runtime.h"
#include <virglrenderer.h>
#include <errno.h>
#include <pthread.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static HvMachine machine;
static HvPcie bus;
static LintelVGpu *gpu;
static LintelGpuAperture test_aperture;
static HvVirtio *v;
static unsigned frame_updates,cursor_updates,irq;
static uint32_t frame_w,frame_h,cursor_x,cursor_y;
static uint8_t frame_first,cursor_first;
static int cursor_visible;
static uint32_t cases;
static unsigned wake_count;
static unsigned pause_calls,resume_calls;
static int test_dev_lock_depth;
static void wake_owner(void *opaque) {(void)opaque;__atomic_add_fetch(&wake_count,1,__ATOMIC_RELAXED);}
struct CallbackArgs {LintelFenceMailbox *mailbox;uint64_t cookie;};
static void *native_callback_thread(void *opaque) {
    struct CallbackArgs *a=opaque;
    lintel_fence_mailbox_callback(a->mailbox,17,4,a->cookie);
    return NULL;
}
static uint64_t readonly_start;
HvRam *hv_ram_lookup(HvMachine *m,uint64_t address) {
    static HvRam ram;
    if(address>=m->size) return NULL;
    ram=(HvRam){.pa=0,.size=m->size,.host=m->ram};
    if(readonly_start) {
        if(address>=readonly_start) {
            ram.pa=readonly_start;ram.size=m->size-readonly_start;
            ram.host=m->ram+readonly_start;ram.readonly=1;
        } else ram.size=readonly_start;
    }
    return &ram;
}
void *hv_phys_ptr(HvMachine *m,uint64_t address,uint64_t length) {
    if(address>m->size || length>m->size-address) return NULL;
    return m->ram+address;
}
void hv_pci_init(HvPciDev *d,uint16_t vendor,uint16_t device,uint32_t cls,uint16_t sv,uint16_t si) {
    memset(d,0,sizeof *d);memcpy(d->config,&vendor,2);memcpy(d->config+2,&device,2);
    memcpy(d->config+8,&cls,4);memcpy(d->config+0x2c,&sv,2);memcpy(d->config+0x2e,&si,2);
}
void hv_pci_add_bar(HvPciDev *d,int bar,uint64_t size,int is64) {d->bar_size[bar]=size;d->bar64[bar]=(uint8_t)is64;}
void hv_pci_set_intx(HvPciDev *d,int level) {(void)d;irq=(unsigned)level;}
void hv_dev_lock(HvMachine *m) {(void)m;assert(!test_dev_lock_depth);test_dev_lock_depth++;}
void hv_dev_unlock(HvMachine *m) {(void)m;assert(test_dev_lock_depth==1);test_dev_lock_depth--;}
void hv_machine_wake(HvMachine *m) {assert(m==&machine);}
int hv_machine_pause_guest(HvMachine *m) {assert(m==&machine && !test_dev_lock_depth);pause_calls++;return 0;}
int hv_machine_resume_guest(HvMachine *m) {assert(m==&machine && !test_dev_lock_depth);resume_calls++;return 0;}
int hv_pcie_attach(HvPcie *b,HvPciDev *d) {
    for(int i=0;i<HV_PCI_SLOTS;i++) if(!b->dev[i]) {b->dev[i]=d;d->bus=b;d->slot=i;return i;}
    return -1;
}
static void frame(void *ctx,const uint8_t *pixels,uint32_t w,uint32_t h,uint32_t stride) {
    (void)ctx;(void)stride;frame_updates++;frame_w=w;frame_h=h;frame_first=pixels?pixels[0]:0;
}
static void cursor(void *ctx,const uint8_t *pixels,uint32_t x,uint32_t y,uint32_t hx,uint32_t hy) {
    (void)ctx;(void)hx;(void)hy;cursor_updates++;cursor_visible=pixels!=NULL;
    cursor_first=pixels?pixels[0]:0;cursor_x=x;cursor_y=y;
}
static void w16(uint64_t a,uint16_t x) {memcpy(machine.ram+a,&x,2);}
static void w32(uint64_t a,uint32_t x) {memcpy(machine.ram+a,&x,4);}
static void w64(uint64_t a,uint64_t x) {memcpy(machine.ram+a,&x,8);}
static uint16_t r16(uint64_t a) {uint16_t x;memcpy(&x,machine.ram+a,2);return x;}
static uint32_t r32(uint64_t a) {uint32_t x;memcpy(&x,machine.ram+a,4);return x;}
static void mmio(uint64_t off,uint64_t value,unsigned size) {
    v->pci.bar_write(&v->pci,4,off,value,size);
    if(v->prepare_reset && (off==0x3000 || (off==0x14 && (uint8_t)value==0)))
        lintel_vgpu_poll(gpu);
}
static void queue(unsigned qi,unsigned size) {
    mmio(0x16,qi,2);mmio(0x18,size,2);
    mmio(0x20,qi?0x6000:0x1000,8);mmio(0x28,qi?0x8000:0x3000,8);
    mmio(0x30,qi?0x9000:0x4000,8);
    memset(machine.ram+v->q[qi].desc,0,16u*size);
    memset(machine.ram+v->q[qi].avail,0,4u+2u*size);
    memset(machine.ram+v->q[qi].used,0,4u+8u*size);
    mmio(0x1c,1,2);
}
static void setup(void) {
    if(gpu) {memset(&bus,0,sizeof bus);lintel_vgpu_destroy(gpu);free(machine.ram);}
    readonly_start=0;
    machine=(HvMachine){.ram=calloc(1,1024*1024),.size=1024*1024};assert(machine.ram);
    memset(&bus,0,sizeof bus);
    LintelVGpuOutput output={.frame=frame,.cursor=cursor};
    gpu=lintel_vgpu_create(&machine,&bus,1280,720,&output);assert(gpu);
    v=lintel_vgpu_transport(gpu);assert(v && bus.dev[0]==&v->pci);
    queue(0,8);queue(1,8);mmio(0x08,1,4);mmio(0x0c,1,4);mmio(0x14,15,1);
    frame_updates=cursor_updates=irq=0;frame_w=frame_h=cursor_x=cursor_y=0;cursor_visible=0;
}
static void descriptor(unsigned qi,unsigned index,uint64_t address,uint32_t len,uint16_t flags,uint16_t next) {
    uint64_t base=v->q[qi].desc+16u*index;
    w64(base,address);w32(base+8,len);w16(base+12,flags);w16(base+14,next);
}
static void available(unsigned qi,uint16_t head) {
    uint64_t base=v->q[qi].avail;uint16_t index=r16(base+2);
    w16(base+4+2u*(index%v->q[qi].size),head);w16(base+2,(uint16_t)(index+1));
}
static void begin(uint32_t type) {memset(machine.ram+0x10000,0,1024);w32(0x10000,type);}
static uint32_t issue(uint32_t len,uint32_t capacity) {
    memset(machine.ram+0x40000,0xcc,512);
    descriptor(0,0,0x10000,len,1,1);descriptor(0,1,0x40000,capacity,2,0);
    uint16_t before=r16(v->q[0].used+2);available(0,0);mmio(0x3000,0,2);
    assert(r16(v->q[0].used+2)==(uint16_t)(before+1));
    return r32(0x40000);
}
static uint32_t last_written(unsigned qi) {
    uint16_t index=(uint16_t)(r16(v->q[qi].used+2)-1);
    return r32(v->q[qi].used+8+8u*(index%v->q[qi].size));
}
static void create_resource(unsigned id,unsigned w,unsigned h) {
    begin(0x101);w32(0x10018,id);w32(0x1001c,1);w32(0x10020,w);w32(0x10024,h);
    assert(issue(40,24)==0x1100);
}
static void backing(unsigned id,unsigned bytes) {
    begin(0x106);w32(0x10018,id);w32(0x1001c,1);w64(0x10020,0x90000);w32(0x10028,bytes);
    assert(issue(48,24)==0x1100);
}
static void transfer(unsigned id,unsigned w,unsigned h) {
    begin(0x105);w32(0x10020,w);w32(0x10024,h);w32(0x10030,id);
    assert(issue(56,24)==0x1100);
}
static LintelNeptune npt;
static uint64_t renderer_cookie;
static int retire_inline;
static int reset_failure;
static unsigned reset_attempts;
static int prepare_test_reset(HvVirtio *transport) {
    assert(transport==v);reset_attempts++;return reset_failure;
}
static void npt_cap(uint32_t id,uint32_t *version,uint32_t *size) {assert(id==7);*version=1;*size=16;}
static void npt_fill(uint32_t id,uint32_t version,void *out) {assert(id==7 && version<=1);memset(out,0x62,16);}
static int npt_create(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    assert((id==17 || id==18) && flags==7 && len==4 && !memcmp(name,"test",4));return 0;
}
static void npt_destroy(uint32_t id) {assert(id==17 || id==18);}
static int npt_submit(void *data,int context,int words) {assert(data && context==17 && words==2);return 0;}
static int npt_fence(uint32_t context,uint32_t flags,uint32_t ring,uint64_t cookie) {
    assert(context==17 && !flags && ring==4);renderer_cookie=cookie;
    if(retire_inline) assert(lintel_neptune_signal_fence(&npt,17,4,cookie));
    return 0;
}
static void npt_poll(uint32_t context) {assert(context==17 || context==18);}
/* Real controller and virtqueue, deliberately mocked native GPU and memory. */
static unsigned blob_created,blob_freed,blob_pins,blob_unpins,device_destroys;
static int device_quiet_failure;
static int device_quiet(void *p,uint32_t id) {(void)p;assert(id==17 || id==18);return device_quiet_failure;}
static int device_drain(void *p,uint32_t id) {(void)p;assert(id==17 || id==18);return 0;}
static int device_resume(void *p,uint32_t id) {(void)p;assert(id==17 || id==18);return 0;}
static int blob_create(const NbCreateArgs *a) {
    assert(a->ctx_id==17 && a->res_handle==9 && a->size==4096 && a->num_iovs==1);
    assert(a->iovecs[0].iov_base==machine.ram+0x90000 && a->iovecs[0].iov_len==4096);
    blob_created++;return 0;
}
static void blob_unref(uint32_t id) {assert(id==9 && blob_pins>blob_unpins);blob_freed++;}
static void blob_attach(int ctx,int id) {assert(ctx==17 && id==9);}
static void blob_detach(int ctx,int id) {assert(ctx==17 && id==9);}
static int blob_map(uint32_t id,void **p,uint64_t *len) {(void)id;(void)p;(void)len;return -1;}
static int blob_unmap(uint32_t id) {(void)id;return -1;}
static int blob_info(uint32_t id,uint32_t *info) {(void)id;*info=0;return 0;}
static void device_destroy(uint32_t id) {assert(id==17);device_destroys++;}
static int device_pin(void *p,uint64_t a,size_t n,void **out,void **lease) {
    (void)p;if(a>machine.size || n>machine.size-a) return -1;
    *out=machine.ram+a;*lease=*out;blob_pins++;return 0;
}
static void device_unpin(void *p,void *lease) {(void)p;assert(lease && blob_freed);blob_unpins++;}
static int device_install(void *p,uint64_t o,void *base,uint64_t n,uint32_t info) {
    (void)p;(void)o;(void)base;(void)n;(void)info;return -1;
}
static int device_remove(void *p,uint64_t o,uint64_t n) {(void)p;(void)o;(void)n;return -1;}
static int present_blob(void *p,const LintelGpuScanout *s,const uint8_t *pixels,uint64_t size) {
    (void)p;(void)s;(void)pixels;(void)size;return 0;
}
/* Fake native exports: the production binding/runtime are real; this test
 * deliberately does not initialize DXMT, Metal or a GPU. */
static struct virgl_renderer_callbacks *native_callbacks;
static void *native_cookie;
static int native_init_fail,native_inline;
static unsigned native_initializations,native_cleanups;
static unsigned native_suspend_calls,native_drain_calls,native_resume_calls;
int virgl_renderer_init(void *cookie,int flags,struct virgl_renderer_callbacks *callbacks) {
    const int want=VIRGL_RENDERER_NO_VIRGL|VIRGL_RENDERER_NEPTUNE|VIRGL_RENDERER_RENDER_SERVER|VIRGL_RENDERER_USE_EXTERNAL_BLOB;
    assert(flags==want && callbacks && callbacks->version==3 && callbacks->write_context_fence);
    if(native_init_fail) return -3;
    assert(!native_callbacks);native_callbacks=callbacks;native_cookie=cookie;native_initializations++;return 0;
}
void virgl_renderer_cleanup(void *cookie) {assert(native_callbacks && cookie==native_cookie);native_callbacks=NULL;native_cookie=NULL;native_cleanups++;}
void virgl_renderer_get_cap_set(uint32_t i,uint32_t *v,uint32_t *n) {npt_cap(i,v,n);}
void virgl_renderer_fill_caps(uint32_t i,uint32_t v,void *p) {npt_fill(i,v,p);}
int virgl_renderer_context_create_with_flags(uint32_t i,uint32_t f,uint32_t n,const char *p) {return npt_create(i,f,n,p);}
void virgl_renderer_context_destroy(uint32_t i) {assert(i==17 || i==18);device_destroys++;}
int virgl_renderer_context_suspend(uint32_t i) {native_suspend_calls++;return device_quiet(NULL,i);}
int virgl_renderer_context_drain(uint32_t i) {native_drain_calls++;return device_drain(NULL,i);}
int virgl_renderer_context_resume(uint32_t i) {native_resume_calls++;return device_resume(NULL,i);}
int virgl_renderer_submit_cmd(void *p,int i,int n) {return npt_submit(p,i,n);}
int virgl_renderer_context_create_fence(uint32_t i,uint32_t f,uint32_t r,uint64_t c) {
    int rc=npt_fence(i,f,r,c);
    if(!rc && native_inline) native_callbacks->write_context_fence(native_cookie,i,r,c);
    return rc;
}
void virgl_renderer_context_poll(uint32_t i) {npt_poll(i);}
int virgl_renderer_resource_create_blob(const struct virgl_renderer_resource_create_blob_args *a) {
    NbCreateArgs b={a->res_handle,a->ctx_id,a->blob_mem,a->blob_flags,a->blob_id,a->size,a->iovecs,a->num_iovs};return blob_create(&b);
}
void virgl_renderer_resource_unref(uint32_t i) {blob_unref(i);}
void virgl_renderer_ctx_attach_resource(int c,int i) {blob_attach(c,i);}
void virgl_renderer_ctx_detach_resource(int c,int i) {blob_detach(c,i);}
int virgl_renderer_resource_map(uint32_t i,void **p,uint64_t *n) {return blob_map(i,p,n);}
int virgl_renderer_resource_unmap(uint32_t i) {return blob_unmap(i);}
int virgl_renderer_resource_get_map_info(uint32_t i,uint32_t *p) {return blob_info(i,p);}
static LintelDeviceControl *setup_device(void) {
    setup();mmio(0x14,0,1);retire_inline=0;
    blob_created=blob_freed=blob_pins=blob_unpins=device_destroys=0;device_quiet_failure=0;
    LintelNeptuneApi bridge={npt_cap,npt_fill,npt_create,device_destroy,npt_submit,npt_fence,npt_poll};
    NbApi blobs={blob_create,blob_unref,blob_attach,blob_detach,blob_map,blob_unmap,
                 blob_info,npt_create,device_destroy};
    NbMemory memory={NULL,device_pin,device_unpin,device_install,device_remove,4096,4096};
    LintelDeviceHost host={.opaque=NULL,.suspend_context=device_quiet,
        .drain_context=device_drain,.resume_context=device_resume};LintelDeviceControl *device=NULL;
    assert(!lintel_device_open(&device,&bridge,&blobs,&memory,&host));
    assert(!lintel_vgpu_bind_device_for_bringup(gpu,device));
    assert(v->features==HV_VIRTIO_F_VERSION_1 && v->config[12]==0);
    memset(&test_aperture,0,sizeof test_aperture);
    assert(!lintel_aperture_init(&test_aperture,4096));
    assert(!lintel_vgpu_attach_aperture_for_bringup(gpu,&test_aperture));
    assert(lintel_vgpu_enable_neptune_for_bringup(gpu)==0);
    assert(lintel_vgpu_enable_neptune_for_bringup(gpu)<0);
    assert(lintel_vgpu_attach_aperture_for_bringup(gpu,&test_aperture)<0);
    assert(v->pci.bar_size[2]==4096 && v->pci.bar64[2]);
    assert(v->pci.config[0x71]==0x84 && v->pci.config[0x84]==9 &&
           v->pci.config[0x86]==24 && v->pci.config[0x87]==8 &&
           v->pci.config[0x88]==2 && v->pci.config[0x89]==1);
    assert(v->features==(HV_VIRTIO_F_VERSION_1|HV_VIRTIO_GPU_F_VIRGL|
                         HV_VIRTIO_GPU_F_RESOURCE_BLOB|HV_VIRTIO_GPU_F_CONTEXT_INIT));
    assert(v->config[12]==1); /* only Neptune is available from this backend */
    queue(0,8);queue(1,8);mmio(0x14,15,1);
    begin(0x108);w32(0x10018,0);assert(issue(32,40)==0x1102);
    assert(last_written(0)==40 && r32(0x40018)==7 && r32(0x4001c)==1 && r32(0x40020)==16);cases++;
    begin(0x108);w32(0x10018,1);assert(issue(32,40)==0x1205);cases++;
    begin(0x109);w32(0x10018,7);w32(0x1001c,1);assert(issue(32,40)==0x1103);
    assert(last_written(0)==40 && machine.ram[0x40018]==0x62);cases++;
    begin(0x200);w32(0x10010,17);w32(0x10018,4);w32(0x1001c,7);memcpy(machine.ram+0x10020,"test",4);
    assert(issue(96,24)==0x1100);return device;
}
static void setup3d(void) {
    setup();mmio(0x14,0,1);lintel_neptune_close(&npt);
    LintelNeptuneApi api={.get_cap_set=npt_cap,.fill_caps=npt_fill,.context_create_with_flags=npt_create,
        .context_destroy=npt_destroy,.submit_cmd=npt_submit,.context_create_fence=npt_fence,.context_poll=npt_poll};
    assert(!lintel_neptune_open(&npt,&api));
    assert(!lintel_vgpu_bind_neptune_for_bringup(gpu,&npt));
    queue(0,8);queue(1,8);mmio(0x14,15,1);retire_inline=0;
    assert(v->features==HV_VIRTIO_F_VERSION_1 && v->config[12]==0);
    begin(0x200);w32(0x10010,17);w32(0x10018,4);w32(0x1001c,7);memcpy(machine.ram+0x10020,"test",4);
    assert(issue(96,24)==0x1100);
}
static uint16_t deferred_submit(void) {
    begin(0x207);w32(0x10004,3);w64(0x10008,0xabcdef0123456789ULL);w32(0x10010,17);
    machine.ram[0x10014]=4;w32(0x10018,8);w32(0x10020,123);w32(0x10024,456);
    descriptor(0,0,0x10000,40,1,1);descriptor(0,1,0x40000,24,2,0);
    uint16_t before=r16(v->q[0].used+2);available(0,0);mmio(0x3000,0,2);return before;
}

int main(void) {
    setup();assert(v->features==HV_VIRTIO_F_VERSION_1 && r32(0)==0);
    assert(v->config[8]==1 && v->config[12]==0);cases++;
    begin(0x100);assert(issue(24,408)==0x1101);
    assert(r32(0x40020)==1280 && r32(0x40024)==720 && last_written(0)==408);cases++;
    begin(0x100);issue(24,24);assert(last_written(0)==0);cases++;
    begin(0x108);assert(issue(32,24)==0x1200); /* no 3D capsets */cases++;
    create_resource(7,4,4);backing(7,64);memset(machine.ram+0x90000,0x6a,64);transfer(7,4,4);
    begin(0x103);w32(0x10020,4);w32(0x10024,4);w32(0x1002c,7);
    assert(issue(48,24)==0x1100 && frame_w==4 && frame_h==4 && frame_first==0x6a);cases++;
    begin(0x104);w32(0x10020,4);w32(0x10024,4);w32(0x10028,7);
    unsigned old_frames=frame_updates;assert(issue(48,24)==0x1100 && frame_updates==old_frames+1);cases++;
    begin(0x102);w32(0x10018,7);assert(issue(32,24)==0x1100 && frame_w==0);cases++;
    begin(0x101);w32(0x10004,1);w64(0x10008,0xfedcba9876543210ULL);
    w32(0x10018,8);w32(0x1001c,1);w32(0x10020,1);w32(0x10024,1);
    assert(issue(40,24)==0x1100 && r32(0x40004)==1 && r32(0x40008)==0x76543210);cases++;
    begin(0x101);w32(0x10010,9);w32(0x10018,9);w32(0x1001c,1);w32(0x10020,1);w32(0x10024,1);
    assert(issue(40,24)==0x1205);cases++;
    begin(0x102);w32(0x10018,9);assert(issue(32,24)==0x1203);cases++;

    setup();begin(0x100);
    descriptor(0,0,0x10000,12,1,2);descriptor(0,2,0x1000c,12,1,1);descriptor(0,1,0x40000,408,2,0);
    available(0,0);mmio(0x3000,0,2);assert(r32(0x40000)==0x1101);cases++;
    setup();begin(0x100);descriptor(0,0,0x10000,24,1,0);available(0,0);mmio(0x3000,0,2);
    assert((v->status&0x40) && v->q[0].last_avail==0 && !v->q[0].out[0]);cases++;
    setup();begin(0x100);descriptor(0,0,0x10000,24,4,0);available(0,0);mmio(0x3000,0,2);
    assert(v->status&0x40);cases++;
    setup();descriptor(0,0,UINT64_MAX-4,16,0,0);available(0,0);mmio(0x3000,0,2);
    assert(v->status&0x40);cases++;
    setup();mmio(0x16,0,2);mmio(0x20,UINT64_MAX-15,8);available(0,0);mmio(0x3000,0,2);
    assert(v->status&0x40);cases++;
    setup();v->q[0].out[0]=1;descriptor(0,0,0x10000,24,0,0);available(0,0);mmio(0x3000,0,2);
    assert((v->status&0x40) && v->q[0].out[0]==1 && v->q[0].last_avail==0);cases++;
    setup();w16(v->q[0].avail+2,9);mmio(0x3000,0,2);assert(v->status&0x40);cases++;
    setup();available(0,999);mmio(0x3000,0,2);assert(v->status&0x40);cases++;
    setup();begin(0x100);descriptor(0,0,0x10000,24,1,1);descriptor(0,1,0x10000,408,2,0);
    available(0,0);mmio(0x3000,0,2);assert(last_written(0)==0);cases++;
    setup();begin(0x100);descriptor(0,0,0x10000,24,3,1);descriptor(0,1,0x40000,408,0,0);
    available(0,0);mmio(0x3000,0,2);assert(last_written(0)==0);cases++;
    setup();begin(0x100);issue(65569,408);assert(last_written(0)==0);cases++;
    setup();begin(0x100);v->q[0].last_avail=65535;w16(v->q[0].avail+2,65535);w16(v->q[0].used+2,65535);
    assert(issue(24,408)==0x1101 && r16(v->q[0].used+2)==0);cases++;

    setup();create_resource(7,64,64);backing(7,16384);memset(machine.ram+0x90000,0x42,16384);transfer(7,64,64);
    begin(0x300);w32(0x1001c,30);w32(0x10020,40);w32(0x10028,7);w32(0x1002c,3);w32(0x10030,4);
    descriptor(1,0,0x10000,56,0,0);available(1,0);mmio(0x3004,1,2);
    assert(cursor_visible && cursor_x==30 && cursor_y==40 && cursor_first==0x42 && last_written(1)==0);cases++;
    begin(0x301);w32(0x1001c,51);w32(0x10020,61);
    available(1,0);mmio(0x3004,1,2);assert(cursor_visible && cursor_x==51 && cursor_y==61);cases++;
    mmio(0x14,0,1);assert(v->status==0 && v->q[0].enabled==0 && !cursor_visible && frame_w==0);cases++;
    queue(0,8);mmio(0x14,15,1);begin(0x102);w32(0x10018,7);assert(issue(32,24)==0x1203);cases++;

    setup();mmio(0x14,0,1);queue(0,256);mmio(0x14,15,1);begin(0x100);
    for(unsigned i=0;i<128;i++) {
        descriptor(0,2*i,0x10000,24,1,(uint16_t)(2*i+1));
        descriptor(0,2*i+1,0x40000+512*i,408,2,0);available(0,(uint16_t)(2*i));
    }
    mmio(0x3000,0,2);assert(r16(v->q[0].used+2)==64);
    lintel_vgpu_poll(gpu);assert(r16(v->q[0].used+2)==128);cases++;
    assert(irq);assert(v->pci.bar_read(&v->pci,4,0x1000,1)==1 && !irq);cases++;
    setup();for(unsigned id=1;id<=4;id++) create_resource(id,8192,1024);
    begin(0x101);w32(0x10018,5);w32(0x1001c,1);w32(0x10020,1);w32(0x10024,1);
    assert(issue(40,24)==0x1201);cases++;
    begin(0x102);w32(0x10018,1);assert(issue(32,24)==0x1100);
    create_resource(5,1,1);cases++;
    setup();readonly_start=0xf0000;begin(0x100);
    descriptor(0,0,0x10000,24,1,1);descriptor(0,1,0xf0000,408,2,0);
    available(0,0);mmio(0x3000,0,2);assert(v->status&0x40);cases++;
    setup();readonly_start=0x4000;descriptor(0,0,0x1000,24,0,0);
    available(0,0);mmio(0x3000,0,2);assert(v->status&0x40);cases++;
    setup();readonly_start=0xf0000;begin(0x100);
    descriptor(0,0,0x10000,24,1,1);descriptor(0,1,0xeffff,408,2,0);
    available(0,0);mmio(0x3000,0,2);assert(v->status&0x40);cases++;
    setup3d();assert(lintel_vgpu_bind_neptune_for_bringup(gpu,&npt)<0);cases++;
    uint16_t before=deferred_submit();
    assert(r16(v->q[0].used+2)==before && v->q[0].out[0]);cases++;
    assert(!lintel_neptune_signal_fence(&npt,17,5,renderer_cookie));
    lintel_vgpu_poll(gpu);assert(r16(v->q[0].used+2)==before);cases++;
    /* The guest may rewrite its descriptors: completion uses the owned copy. */
    descriptor(0,1,UINT64_MAX-1,24,2,0);
    assert(lintel_neptune_signal_fence(&npt,17,4,renderer_cookie));lintel_vgpu_poll(gpu);
    assert(r16(v->q[0].used+2)==(uint16_t)(before+1) && !v->q[0].out[0]);
    assert(r32(0x40000)==0x1100 && r32(0x40008)==0x23456789 && r32(0x40010)==17 && machine.ram[0x40014]==4);cases++;
    before=deferred_submit();uint64_t stale=renderer_cookie;
    mmio(0x14,0,1);assert(r16(0x4002)==before);
    assert(!lintel_neptune_signal_fence(&npt,17,4,stale));
    queue(0,8);mmio(0x14,15,1);lintel_vgpu_poll(gpu);assert(r16(0x4002)==0);cases++;
    setup3d();retire_inline=1;before=deferred_submit();
    assert(r16(v->q[0].used+2)==(uint16_t)(before+1) && r32(0x40000)==0x1100);cases++;
    setup3d();before=deferred_submit();stale=renderer_cookie;
    /* A second request reusing an outstanding head must not overwrite it. */
    available(0,0);mmio(0x3000,0,2);assert(v->status&0x40);
    assert(lintel_neptune_signal_fence(&npt,17,4,stale));lintel_vgpu_poll(gpu);
    assert(r16(0x4002)==before);mmio(0x14,0,1);cases++;
    setup3d();before=deferred_submit();uint64_t old_descriptor=v->q[0].desc;
    mmio(0x16,0,2);mmio(0x20,0x6000,8);
    assert((v->status&0x40) && v->q[0].desc==old_descriptor && r16(0x4002)==before);cases++;
    /* A failing backend reset keeps outstanding descriptors and prevents even
     * direct asynchronous write/push, until a successful explicit retry. */
    setup3d();before=deferred_submit();stale=renderer_cookie;
    old_descriptor=v->q[0].desc;uint64_t old_features=v->driver_features;
    v->prepare_reset=prepare_test_reset;reset_attempts=0;reset_failure=1;
    mmio(0x14,0,1);
    assert(reset_attempts==1 && v->reset_blocked && (v->status&0x40));
    assert(v->q[0].out[0] && v->q[0].desc==old_descriptor && v->driver_features==old_features);
    assert(v->isr&2);cases++;
    mmio(0x14,15,1);mmio(0x16,0,2);mmio(0x20,0x6000,8);mmio(0x3000,0,2);
    assert((v->status&0x40) && v->q[0].desc==old_descriptor && r16(0x4002)==before);
    HvVirtqElem held={.head=0,.nseg=1,.seg={{.addr=0x40000,.len=24,.write=1}}};
    uint8_t bytes[24]={0};assert(!hv_virtq_write(v,&held,0,bytes,sizeof bytes));
    hv_virtq_push(v,0,&held,24);assert(v->q[0].out[0] && r16(0x4002)==before);
    assert(lintel_neptune_signal_fence(&npt,17,4,stale));lintel_vgpu_poll(gpu);
    assert(r16(0x4002)==before);cases++;
    mmio(0x14,0,1);assert(reset_attempts==2 && v->reset_blocked && v->q[0].out[0]);
    reset_failure=0;mmio(0x14,0,1);
    assert(reset_attempts==3 && !v->reset_blocked && !v->status && !v->q[0].enabled);
    assert(!lintel_neptune_signal_fence(&npt,17,4,stale) && r16(0x4002)==before);cases++;
    /* Actual controller dispatch, blob leases, and deferred completions run
     * through the real transport; the native renderer is a mock. */
    LintelDeviceControl *device=setup_device();
    /* Synthetic test mapping; real integration must use the controller's own
     * blob window. Exercise real GPU PCI callbacks and host atomic access. */
    uint64_t generation=0, expected=7;uint64_t *shared=calloc(1,4096);assert(shared);
    assert(!lintel_aperture_install(&test_aperture,1,0,shared,4096,4096,&generation));
    v->pci.bar_write(&v->pci,2,0,7,4);
    assert(v->pci.bar_read(&v->pci,2,0,4)==7);
    assert(v->pci.bar_compare_exchange(&v->pci,2,0,4,&expected,9)==1 && expected==7 && *shared==9);
    expected=7;assert(v->pci.bar_compare_exchange(&v->pci,2,0,4,&expected,10)==1 && expected==9 && *shared==9);
    assert(v->pci.bar_compare_exchange(&v->pci,2,1,4,&expected,10)<0);
    assert(v->pci.bar_compare_exchange(&v->pci,4,0,4,&expected,10)==0);
    assert(!lintel_aperture_remove(&test_aperture,1,generation));
    assert(v->pci.bar_compare_exchange(&v->pci,2,0,4,&expected,10)<0);free(shared);cases++;
    assert(lintel_vgpu_unbind_device(gpu)<0);
    /* The actual Windows WDDM driver sends a zeroed GET_DISPLAY_INFO header.
     * Discovering a mode does not imply a working 3D scanout. */
    begin(0x100);assert(issue(24,408)==0x1101 && last_written(0)==408);
    assert(r32(0x40020)==1280 && r32(0x40024)==720 && r32(0x40028)==1);cases++;
    begin(0x100);issue(24,24);assert(last_written(0)==0);cases++;
    begin(0x100);w32(0x10004,1);assert(issue(24,408)==0x1205);cases++;
    begin(0x100);w32(0x10010,17);assert(issue(24,408)==0x1205);cases++;
    begin(0x100);w32(0x10014,1);assert(issue(24,408)==0x1205);cases++;
    begin(0x100);assert(issue(25,408)==0x1205);cases++;
    begin(0x101);assert(issue(40,24)==0x1205); /* no parallel 2D ID pool */
    begin(0x10c);w32(0x10010,17);w32(0x10018,9);w32(0x1001c,3);w32(0x10020,1);
    w32(0x10024,1);w64(0x10028,123);w64(0x10030,4096);w64(0x10038,0x90000);w32(0x10040,4096);
    assert(issue(72,24)==0x1100 && blob_created==1 && blob_pins==1);cases++;
    before=deferred_submit();stale=renderer_cookie;
    assert(r16(0x4002)==before && v->q[0].out[0]);
    LintelFenceMailbox *mailbox=lintel_fence_mailbox_create(wake_owner,NULL);assert(mailbox);
    struct CallbackArgs cb={mailbox,stale};pthread_t worker;
    assert(!pthread_create(&worker,NULL,native_callback_thread,&cb));assert(!pthread_join(worker,NULL));
    assert(__atomic_load_n(&wake_count,__ATOMIC_RELAXED)==1 && r16(0x4002)==before);
    assert(lintel_fence_mailbox_pump(mailbox,gpu)==1);
    assert(r16(0x4002)==(uint16_t)(before+1) && r32(0x40000)==0x1100);
    assert(lintel_fence_mailbox_pump(mailbox,gpu)==0);cases++;
    lintel_fence_mailbox_destroy(mailbox); /* test has no live callback producer */
    before=deferred_submit();stale=renderer_cookie;device_quiet_failure=1;
    mmio(0x14,0,1);
    assert(v->reset_blocked && v->q[0].out[0] && !blob_freed && !blob_unpins && !device_destroys);
    assert(lintel_vgpu_unbind_device(gpu)<0);
    assert(lintel_vgpu_signal_device_fence(gpu,17,4,stale));lintel_vgpu_poll(gpu);
    assert(r16(0x4002)==before && !blob_freed);cases++;
    device_quiet_failure=0;mmio(0x14,0,1);
    assert(!v->reset_blocked && !v->status && !v->q[0].enabled);
    assert(blob_freed==1 && blob_unpins==1 && device_destroys==1);
    assert(!lintel_vgpu_signal_device_fence(gpu,17,4,stale));
    assert(!lintel_vgpu_unbind_device(gpu));assert(!lintel_device_close(&device) && !device);cases++;
    device=setup_device();device_quiet_failure=1;
    begin(0x201);w32(0x10010,17);
    assert(issue(24,24)==0x1200 && (v->status&0x40) && (v->isr&2));
    mmio(0x14,15,1);assert(v->status&0x40); /* only reset may clear it */
    mmio(0x14,0,1);assert(v->reset_blocked && !device_destroys);
    device_quiet_failure=0;mmio(0x14,0,1);
    assert(!v->status && device_destroys==1);
    assert(!lintel_vgpu_unbind_device(gpu));assert(!lintel_device_close(&device));cases++;
    /* A lost native callback is not success: mailbox overflow quarantines the
     * frontend, preserves held queues and requires a real successful reset. */
    device=setup_device();before=deferred_submit();stale=renderer_cookie;
    mailbox=lintel_fence_mailbox_create(NULL,NULL);assert(mailbox);
    for(unsigned i=0;i<257;i++) lintel_fence_mailbox_callback(mailbox,17,4,stale);
    assert(lintel_fence_mailbox_pump(mailbox,gpu)==-EOVERFLOW);
    assert(v->reset_blocked && (v->status&0x40) && v->q[0].out[0] && r16(0x4002)==before);
    mmio(0x14,0,1);assert(!v->reset_blocked && !v->status);
    assert(lintel_fence_mailbox_pump(mailbox,gpu)==-EOVERFLOW); /* sticky: never reuse */
    mmio(0x14,0,1);assert(!v->status);
    lintel_fence_mailbox_destroy(mailbox);
    assert(!lintel_vgpu_unbind_device(gpu) && !lintel_device_close(&device));cases++;
    /* Real public-API runtime/binding and PCI frontend with fake native exports
     * and a fake dlopened backend. No GPU execution is claimed. */
    setup();mmio(0x14,0,1);retire_inline=0;native_inline=1;device_quiet_failure=0;
    LintelGpuAperture native_aperture={0};LintelBlobWindow window={0};NbMemory native_memory={0};
    assert(!lintel_aperture_init(&native_aperture,4096));
    assert(!lintel_blob_window_memory(&window,&native_aperture,NULL,device_pin,device_unpin,&native_memory));
    LintelDeviceHost native_host={.opaque=NULL,.present_blob=present_blob};LintelVirglRuntime *runtime=NULL,*second=NULL;
    const char *good=getenv("LINTEL_TEST_DXMT_GOOD"),*bad=getenv("LINTEL_TEST_DXMT_BAD");assert(good && bad);
    assert(!setenv("NPT_BACKEND","wrong",1) && !setenv("NPT_D3D11_LIBRARY_PATH",good,1) && !setenv("NPT_DXGI_LIBRARY_PATH",good,1) && !setenv("NPT_D3D12_LIBRARY_PATH",good,1));
    assert(lintel_virgl_runtime_open(&runtime,gpu,&window,&native_memory,&native_aperture,&native_host,NULL,NULL)==-EINVAL && !runtime);
    assert(!setenv("NPT_BACKEND","dxmt",1) && !setenv("NPT_D3D11_LIBRARY_PATH",bad,1) && !setenv("NPT_DXGI_LIBRARY_PATH",bad,1) && !setenv("NPT_D3D12_LIBRARY_PATH",bad,1));
    assert(lintel_virgl_runtime_open(&runtime,gpu,&window,&native_memory,&native_aperture,&native_host,NULL,NULL)==-EPROTO && !runtime);
    assert(!setenv("NPT_D3D11_LIBRARY_PATH",good,1) && !setenv("NPT_DXGI_LIBRARY_PATH",good,1) && !setenv("NPT_D3D12_LIBRARY_PATH",good,1));
    assert(!setenv("NPT_CAPSET_D3D12","1",1));
    assert(lintel_virgl_runtime_open(&runtime,gpu,&window,&native_memory,&native_aperture,&native_host,NULL,NULL)==-EINVAL && !runtime);
    assert(!unsetenv("NPT_CAPSET_D3D12"));
    native_init_fail=1;
    assert(lintel_virgl_runtime_open(&runtime,gpu,&window,&native_memory,&native_aperture,&native_host,NULL,NULL)==-3 && !runtime);
    native_init_fail=0;
    assert(!lintel_virgl_runtime_open(&runtime,gpu,&window,&native_memory,&native_aperture,&native_host,wake_owner,NULL));
    assert(lintel_virgl_runtime_open(&second,gpu,&window,&native_memory,&native_aperture,&native_host,NULL,NULL)==-EBUSY && !second);
    queue(0,8);queue(1,8);mmio(0x14,15,1);
    begin(0x200);w32(0x10010,17);w32(0x10018,4);w32(0x1001c,7);memcpy(machine.ram+0x10020,"test",4);
    descriptor(0,0,0x10000,96,1,1);descriptor(0,1,0x40000,24,2,0);
    uint16_t pre_notify=r16(v->q[0].used+2);available(0,0);
    v->pci.bar_write(&v->pci,4,0x3000,0,2);
    assert(r16(v->q[0].used+2)==pre_notify); /* no render work under PCI/dev lock */
    lintel_vgpu_poll(gpu);
    assert(r16(v->q[0].used+2)==(uint16_t)(pre_notify+1) && r32(0x40000)==0x1100);
    begin(0x200);w32(0x10010,18);w32(0x10018,4);w32(0x1001c,7);memcpy(machine.ram+0x10020,"test",4);
    assert(issue(96,24)==0x1100);
    before=deferred_submit();assert(r16(0x4002)==before);
    assert(lintel_virgl_runtime_pump(runtime)==1 && r16(0x4002)==(uint16_t)(before+1));
    begin(0x201);w32(0x10010,17);assert(issue(24,24)==0x1100);
    assert(native_suspend_calls>=2 && native_drain_calls>=2 && native_resume_calls==1);
    assert(lintel_virgl_runtime_close(&runtime)<0 && runtime && !native_cleanups);
    device_quiet_failure=1;mmio(0x14,0,1);
    assert(v->reset_blocked && lintel_virgl_runtime_close(&runtime)<0 && runtime);
    device_quiet_failure=0;mmio(0x14,0,1);
    assert(!lintel_virgl_runtime_close(&runtime) && !runtime && native_initializations==1 && native_cleanups==1);
    assert(native_suspend_calls>=3 && native_drain_calls>=2 && native_resume_calls==1);
    assert(pause_calls==resume_calls && pause_calls>0 && !test_dev_lock_depth);cases++;
    memset(&bus,0,sizeof bus);lintel_vgpu_destroy(gpu);gpu=NULL;free(machine.ram);
    lintel_neptune_close(&npt);
    printf("PASS: %u PCI/virtqueue/GPU integration cases; engine RAM lookup and bus IRQ edges stubbed\n",cases);
    return 0;
}
