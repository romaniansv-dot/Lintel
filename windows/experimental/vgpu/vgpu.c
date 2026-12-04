/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vgpu.h"
#include "neptune_control.h"
#include "machine.h"
#include "../gpu2d/control.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define REQUEST_2D_LIMIT (32u + GPU2D_MAX_ENTRIES * 16u)
#define REQUEST_LIMIT (32u + LINTEL_NEPTUNE_MAX_COMMAND_BYTES)
#define RESPONSE_LIMIT (24u + LINTEL_NEPTUNE_MAX_CAP_BYTES)
#define DEFERRED_WRITE UINT32_MAX
#define DRAIN_BUDGET 64u
#define WORK_RESET (1u << 31)
struct LintelVGpu {
    HvVirtio virtio;
    pthread_mutex_t mutex;
    Gpu2dControl control;
    LintelVGpuOutput output;
    uint8_t request[REQUEST_LIMIT];
    uint8_t response[RESPONSE_LIMIT];
    uint32_t preferred_width, preferred_height;
    LintelNptControl neptune;
    LintelDeviceControl *device;
    LintelGpuAperture *aperture;
    atomic_uint work_pending;
    uint64_t next_ticket;
    struct {
        int active;
        uint64_t ticket;
        HvVirtqElem element;
    } held[LINTEL_NEPTUNE_MAX_PENDING];
    uint32_t cursor_id, cursor_x, cursor_y, hot_x, hot_y;
    uint64_t (*read)(HvPciDev *,int,uint64_t,unsigned);
    void (*write)(HvPciDev *,int,uint64_t,uint64_t,unsigned);
};
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static void wr32(uint8_t *p,uint32_t v) { for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i)); }
static void fail_header(uint8_t *out,const uint8_t *in,uint32_t type) {
    memset(out,0,24);wr32(out,type);
    uint32_t flags=rd32(in+4);
    if(flags&1u) {
        wr32(out+4,flags&3u);memcpy(out+8,in+8,12);
        if(flags&2u) out[20]=in[20];
    }
}
static const void *map(void *opaque,uint64_t address,size_t size) {
    LintelVGpu *g=opaque;
    if(address>UINT64_MAX-size) return NULL;
    return hv_phys_ptr(g->virtio.m,address,size);
}
static Gpu2dResource *resource(LintelVGpu *g,uint32_t id) {
    if(!id) return NULL;
    for(unsigned i=0;i<GPU2D_RESOURCES;i++)
        if(g->control.slots[i].id==id) return &g->control.slots[i].image;
    return NULL;
}
static void publish_frame(LintelVGpu *g) {
    if(!g->output.frame) return;
    Gpu2dResource *r=resource(g,g->control.scanout_id);
    if(!r) {g->output.frame(g->output.opaque,NULL,0,0,0);return;}
    size_t offset=(size_t)g->control.y*r->stride+(size_t)g->control.x*4;
    g->output.frame(g->output.opaque,r->pixels+offset,g->control.width,g->control.height,r->stride);
}
static void publish_cursor(LintelVGpu *g) {
    if(!g->output.cursor) return;
    Gpu2dResource *r=resource(g,g->cursor_id);
    const uint8_t *pixels=r && r->width==64 && r->height==64 ? r->pixels : NULL;
    g->output.cursor(g->output.opaque,pixels,g->cursor_x,g->cursor_y,g->hot_x,g->hot_y);
}
static int prepare_device_reset(HvVirtio *v) {
    LintelVGpu *g=v->dev;
    if(!g->device) return 0;
    atomic_fetch_or_explicit(&g->work_pending,WORK_RESET,memory_order_release);
    hv_machine_wake(v->m);
    /* GPU/resource cleanup must run from CPU 0's owner loop after all guest
     * vCPUs are parked, never from the PCI MMIO callback under dev_mu. */
    return -EINPROGRESS;
}
static void reset(HvVirtio *v) {
    LintelVGpu *g=v->dev;
    atomic_store_explicit(&g->work_pending,0,memory_order_release);
    lintel_npt_control_reset(&g->neptune);
    memset(g->held,0,sizeof g->held);
    gpu2d_control_destroy(&g->control);
    gpu2d_control_init(&g->control,map,g,g->preferred_width,g->preferred_height);
    g->cursor_id=g->cursor_x=g->cursor_y=g->hot_x=g->hot_y=0;
    publish_frame(g);publish_cursor(g);
}
/* Every accessed byte, including response buffers, must already be mapped.
 * Guest readable descriptors must precede writable descriptors. Reject length
 * overflow, aliasing descriptor directions, and oversized requests before any
 * command can mutate a resource. */
static bool validate(LintelVGpu *g,const HvVirtqElem *e,uint32_t *readable,uint32_t *writable) {
    uint64_t in=0,out=0;bool seen_write=false;
    for(int i=0;i<e->nseg;i++) {
        const HvVirtqSeg *s=&e->seg[i];
        if(s->addr>UINT64_MAX-s->len || (s->len && !hv_phys_ptr(g->virtio.m,s->addr,s->len))) return false;
        if(s->write) {seen_write=true;out+=s->len;}
        else {if(seen_write && s->len) return false;in+=s->len;}
        if(in>REQUEST_LIMIT || out>UINT32_MAX) return false;
        /* A malicious guest must not use response writes to modify a request
         * or another response span while the device is completing it. */
        for(int j=0;j<i;j++) {
            const HvVirtqSeg *p=&e->seg[j];
            if((s->write || p->write) && s->len && p->len &&
               s->addr<p->addr+p->len && p->addr<s->addr+s->len) return false;
        }
    }
    *readable=(uint32_t)in;*writable=(uint32_t)out;return true;
}
static uint32_t execute_control(LintelVGpu *g,const HvVirtqElem *e,uint32_t size,uint32_t capacity) {
    HvVirtio *v=&g->virtio;
    if(size<24 || capacity<24 || hv_virtq_read(v,e,0,g->request,size)!=size) return 0;
    uint32_t command=rd32(g->request),flags=rd32(g->request+4);
    if(size>REQUEST_2D_LIMIT && !g->device && !(g->neptune.renderer && command==0x207)) return 0;
    /* Display discovery owns no resource IDs and can coexist with the blob
     * controller. Do not manufacture a completion for fenced queries: renderer
     * timeline ordering is not yet implemented for this path. */
    if(g->device && command==0x100 && !lintel_device_is_blocked(g->device)) {
        if(size!=24 || flags || rd32(g->request+16) || rd32(g->request+20)) {
            fail_header(g->response,g->request,0x1205);
            return hv_virtq_write(v,e,0,g->response,24);
        }
        size_t n=gpu2d_control_execute(&g->control,g->request,size,g->response,
                                      capacity<408?capacity:408);
        return n ? hv_virtq_write(v,e,0,g->response,(uint32_t)n) : 0;
    }
    bool route3d=command==0x108 || command==0x109 || command==0x10c || command==0x10d ||
                 (command>=0x200 && command<=0x209);
    if(g->device || (g->neptune.renderer && route3d)) {
        if(g->next_ticket==UINT64_MAX) return 0;
        uint64_t ticket=++g->next_ticket;
        int held=-1;
        if(command==0x207 && (flags&1)) {
            for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) if(!g->held[i].active) {held=(int)i;break;}
            if(held<0) {
                fail_header(g->response,g->request,0x1200);
                return hv_virtq_write(v,e,0,g->response,24);
            }
            g->held[held].active=1;g->held[held].ticket=ticket;g->held[held].element=*e;
        }
        size_t written=g->device
          ? lintel_device_execute(g->device,ticket,g->request,size,g->response,
                                  capacity<RESPONSE_LIMIT?capacity:RESPONSE_LIMIT)
          : lintel_npt_control_execute(&g->neptune,ticket,g->request,size,g->response,
                                       capacity<RESPONSE_LIMIT?capacity:RESPONSE_LIMIT);
        if(written==LINTEL_NPT_DEFERRED) return DEFERRED_WRITE;
        if(held>=0) g->held[held].active=0;
        return written ? hv_virtq_write(v,e,0,g->response,(uint32_t)written) : 0;
    }
    if(command==0x101 && size>=40 && rd32(g->request+24) && !resource(g,rd32(g->request+24))) {
        uint32_t width=rd32(g->request+32),height=rd32(g->request+36);
        uint64_t resident=0;
        for(unsigned i=0;i<GPU2D_RESOURCES;i++)
            resident+=(uint64_t)g->control.slots[i].image.stride*g->control.slots[i].image.height;
        if(width>8192 || height>8192 || (uint64_t)width*height*4>GPU2D_TOTAL_BYTES-resident) {
            fail_header(g->response,g->request,0x1201); /* OUT_OF_MEMORY, no allocation */
            return hv_virtq_write(v,e,0,g->response,24);
        }
    }
    /* 2D responses only accept the synchronous fence flag. Ring-info and 3D
     * context commands must not accidentally route to a CPU-completed path. */
    size_t written;
    if((flags&~1u) || rd32(g->request+16)!=0) {
        fail_header(g->response,g->request,0x1205);written=24;
    } else {
        written=gpu2d_control_execute(&g->control,g->request,size,g->response,
                                      capacity<408?capacity:408);
    }
    if(!written) return 0;
    if(rd32(g->response)==0x1100) {
        if(command==0x103 || command==0x104 || command==0x102) publish_frame(g);
        if(command==0x102 && !resource(g,g->cursor_id)) {g->cursor_id=0;publish_cursor(g);}
    }
    return hv_virtq_write(v,e,0,g->response,(uint32_t)written);
}
static void execute_cursor(LintelVGpu *g,const HvVirtqElem *e,uint32_t size) {
    if(size!=56 || hv_virtq_read(&g->virtio,e,0,g->request,size)!=size) return;
    uint32_t command=rd32(g->request);
    if((command!=0x300 && command!=0x301) || rd32(g->request+4)!=0 ||
       rd32(g->request+16)!=0 || rd32(g->request+24)!=0) return;
    uint32_t x=rd32(g->request+28),y=rd32(g->request+32);
    if(command==0x300) {
        uint32_t id=rd32(g->request+40),hx=rd32(g->request+44),hy=rd32(g->request+48);
        Gpu2dResource *r=resource(g,id);
        if(id && (!r || r->width!=64 || r->height!=64 || r->format!=GPU2D_BGRA || hx>=64 || hy>=64)) return;
        g->cursor_id=id;g->hot_x=hx;g->hot_y=hy;
    }
    g->cursor_x=x;g->cursor_y=y;publish_cursor(g);
}
static void drain(LintelVGpu *g,int queue) {
    HvVirtio *v=&g->virtio;
    if(!(v->status&4) || !v->q[queue].enabled || (v->status&0xc0)) return;
    bool any=false;
    for(unsigned budget=0;budget<DRAIN_BUDGET;budget++) {
        HvVirtqElem e={0};int result=hv_virtq_pop(v,queue,&e);
        if(result<=0) break; /* transport marks malformed rings NEEDS_RESET */
        uint32_t in=0,out=0,written=0;
        if(validate(g,&e,&in,&out)) {
            if(queue==0) written=execute_control(g,&e,in,out);
            else if(out==0 && !g->device) execute_cursor(g,&e,in);
        }
        if(written!=DEFERRED_WRITE) {hv_virtq_push(v,queue,&e,written);any=true;}
        /* Publish this error response before marking the queue unavailable. */
        if(g->device && lintel_device_is_blocked(g->device)) {
            hv_virtio_needs_reset(v);break;
        }
    }
    if(any) hv_virtio_interrupt(v);
}
static void retire(LintelVGpu *g) {
    if(!g->device && !g->neptune.renderer) return;
    HvVirtio *v=&g->virtio;
    if(v->status&0xc0) return;
    uint64_t ticket;uint8_t header[24];bool any=false;
    for(unsigned budget=0;budget<LINTEL_NEPTUNE_MAX_PENDING;budget++) {
        int ready=g->device ? lintel_device_take_response(g->device,&ticket,header)
                            : lintel_npt_control_take_response(&g->neptune,&ticket,header);
        if(!ready) break;
        for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) if(g->held[i].active && g->held[i].ticket==ticket) {
            uint32_t written=hv_virtq_write(v,&g->held[i].element,0,header,24);
            hv_virtq_push(v,0,&g->held[i].element,written);
            g->held[i].active=0;any=true;break;
        }
    }
    if(any) hv_virtio_interrupt(v);
}
static void notify(HvVirtio *v,int queue) {
    LintelVGpu *g=v->dev;
    if(g->device) {
        atomic_fetch_or_explicit(&g->work_pending,1u<<(unsigned)queue,memory_order_release);
        hv_machine_wake(v->m);
        return;
    }
    drain(g,queue);retire(g);
}
static uint64_t pci_read(HvPciDev *pci,int bar,uint64_t offset,unsigned size) {
    HvVirtio *v=pci->opaque;LintelVGpu *g=v->dev;
    pthread_mutex_lock(&g->mutex);
    uint64_t result=(bar==2 && g->aperture && !v->reset_blocked) ?
        lintel_aperture_read(g->aperture,offset,size) : g->read(pci,bar,offset,size);
    pthread_mutex_unlock(&g->mutex);return result;
}
static void pci_write(HvPciDev *pci,int bar,uint64_t offset,uint64_t value,unsigned size) {
    HvVirtio *v=pci->opaque;LintelVGpu *g=v->dev;
    pthread_mutex_lock(&g->mutex);
    if(bar==2 && g->aperture && !v->reset_blocked) lintel_aperture_write(g->aperture,offset,value,size);
    else if(bar!=2) g->write(pci,bar,offset,value,size);
    pthread_mutex_unlock(&g->mutex);
}
static int pci_compare_exchange(HvPciDev *pci,int bar,uint64_t offset,unsigned size,
                                uint64_t *expected,uint64_t desired) {
    HvVirtio *v=pci->opaque;LintelVGpu *g=v->dev;
    if(bar!=2) return 0; /* leave ordinary VirtIO MMIO behavior alone */
    pthread_mutex_lock(&g->mutex);
    int rc=(g->aperture && !v->reset_blocked) ?
        lintel_aperture_compare_exchange(g->aperture,offset,size,expected,desired) : -1;
    pthread_mutex_unlock(&g->mutex);
    return rc<0 ? -1 : 1; /* comparison result is encoded in *expected */
}
LintelVGpu *lintel_vgpu_create(HvMachine *m,HvPcie *bus,uint32_t width,uint32_t height,const LintelVGpuOutput *output) {
    if(!m || !bus || !width || !height || width>8192 || height>8192) return NULL;
    LintelVGpu *g=calloc(1,sizeof *g);if(!g) return NULL;
    if(pthread_mutex_init(&g->mutex,NULL)!=0) {free(g);return NULL;}
    g->preferred_width=width;g->preferred_height=height;if(output) g->output=*output;
    gpu2d_control_init(&g->control,map,g,width,height);
    HvVirtio *v=&g->virtio;
    hv_virtio_init(v,m,16,0x038000,2,0); /* VirtIO GPU, non-VGA display controller */
    v->dev=g;v->notify=notify;v->reset=reset;v->strict_queues=1;
    wr32(v->config+8,1); /* one scanout */
    wr32(v->config+12,0); /* zero capsets: no 3D/Neptune capability claim */
    v->config_len=16;
    g->read=v->pci.bar_read;g->write=v->pci.bar_write;
    v->pci.bar_read=pci_read;v->pci.bar_write=pci_write;
    v->pci.bar_compare_exchange=pci_compare_exchange;
    if(hv_pcie_attach(bus,&v->pci)<0) {gpu2d_control_destroy(&g->control);pthread_mutex_destroy(&g->mutex);free(g);return NULL;}
    return g;
}
HvVirtio *lintel_vgpu_transport(LintelVGpu *g) {return g?&g->virtio:NULL;}
void lintel_vgpu_poll(LintelVGpu *g) {
    if(!g) return;
    if(g->device) {
        unsigned work=atomic_exchange_explicit(&g->work_pending,0,memory_order_acq_rel);
        if(!work) return;
        int rc=hv_machine_pause_guest(g->virtio.m);
        if(rc) {
            atomic_fetch_or_explicit(&g->work_pending,work,memory_order_release);
            hv_machine_wake(g->virtio.m);
            return;
        }
        hv_dev_lock(g->virtio.m);
        pthread_mutex_lock(&g->mutex);
        if(work&WORK_RESET) {
            rc=lintel_device_reset(g->device);
            if(!rc) rc=hv_virtio_reset_complete(&g->virtio);
            if(rc) hv_virtio_reset_fail(&g->virtio);
        } else if(!g->virtio.reset_pending && !g->virtio.reset_blocked) {
            retire(g);drain(g,0);drain(g,1);retire(g);
        }
        pthread_mutex_unlock(&g->mutex);
        hv_dev_unlock(g->virtio.m);
        rc=hv_machine_resume_guest(g->virtio.m);
        if(rc) {
            /* Never silently leave the guest paused after a failed barrier
             * release. Mark the device unusable and wake the owner loop so a
             * reset/error path can report the failure. */
            lintel_vgpu_quarantine(g);
            hv_machine_wake(g->virtio.m);
        }
        return;
    }
    pthread_mutex_lock(&g->mutex);retire(g);drain(g,0);drain(g,1);retire(g);pthread_mutex_unlock(&g->mutex);
}
void lintel_vgpu_quarantine(LintelVGpu *g) {
    if(!g) return;
    pthread_mutex_lock(&g->mutex);
    g->virtio.reset_blocked=1;
    hv_virtio_needs_reset(&g->virtio);
    pthread_mutex_unlock(&g->mutex);
}
void lintel_vgpu_destroy(LintelVGpu *g) {
    if(!g || g->device) return; /* attached controller must be reset and unbound first */
    lintel_npt_control_reset(&g->neptune);
    gpu2d_control_destroy(&g->control);pthread_mutex_destroy(&g->mutex);free(g);
}

int lintel_vgpu_bind_neptune_for_bringup(LintelVGpu *g,LintelNeptune *renderer) {
    if(!g || !renderer || !renderer->ready) return -1;
    pthread_mutex_lock(&g->mutex);
    if(g->virtio.status || g->virtio.q[0].enabled || g->virtio.q[1].enabled || g->neptune.renderer || g->device) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_CONTEXTS;i++) if(renderer->contexts[i]) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    for(unsigned i=0;i<LINTEL_NEPTUNE_MAX_PENDING;i++) if(renderer->pending[i].state) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    lintel_npt_control_init(&g->neptune,renderer);
    pthread_mutex_unlock(&g->mutex);return 0;
}

int lintel_vgpu_bind_device_for_bringup(LintelVGpu *g,LintelDeviceControl *device) {
    if(!g || !device) return -1;
    pthread_mutex_lock(&g->mutex);
    if(g->virtio.status || g->virtio.q[0].enabled || g->virtio.q[1].enabled ||
       g->virtio.reset_blocked || g->virtio.prepare_reset || g->neptune.renderer || g->device) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    g->device=device;
    g->virtio.prepare_reset=prepare_device_reset;
    pthread_mutex_unlock(&g->mutex);return 0;
}
int lintel_vgpu_enable_neptune_for_bringup(LintelVGpu *g) {
    if(!g) return -1;
    pthread_mutex_lock(&g->mutex);
    if(!g->device || !g->aperture || g->virtio.status ||
       g->virtio.q[0].enabled || g->virtio.q[1].enabled ||
       (g->virtio.features&HV_VIRTIO_GPU_F_VIRGL)) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    /* Neptune capset 7 is exposed only after backend, controller and aperture
     * are all ready. A failed startup therefore remains 2D-only. */
    g->virtio.features|=HV_VIRTIO_GPU_F_VIRGL|HV_VIRTIO_GPU_F_RESOURCE_BLOB|
                        HV_VIRTIO_GPU_F_CONTEXT_INIT;
    wr32(g->virtio.config+12,1);
    g->virtio.config_gen++;
    pthread_mutex_unlock(&g->mutex);return 0;
}
int lintel_vgpu_attach_aperture_for_bringup(LintelVGpu *g,LintelGpuAperture *a) {
    if(!g || !a || !a->size) return -1;
    pthread_mutex_lock(&g->mutex);
    if(!g->device || g->aperture || g->virtio.pci.bar_size[2] || g->virtio.status ||
       g->virtio.reset_blocked || g->virtio.q[0].enabled || g->virtio.q[1].enabled) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++) if(a->maps[i].resource) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    HvPciDev *pci=&g->virtio.pci;
    hv_pci_add_bar(pci,2,a->size,1);
    /* virtio_pci_cap64: SHARED_MEMORY_CFG, ID HOST_VISIBLE. */
    pci->config[0x71]=0x84;
    pci->config[0x84]=0x09;pci->config[0x85]=0;pci->config[0x86]=24;
    pci->config[0x87]=8;pci->config[0x88]=2;pci->config[0x89]=1;
    wr32(pci->config+0x8c,0);wr32(pci->config+0x90,(uint32_t)a->size);
    wr32(pci->config+0x94,0);wr32(pci->config+0x98,(uint32_t)(a->size>>32));
    g->aperture=a;
    pthread_mutex_unlock(&g->mutex);return 0;
}
int lintel_vgpu_signal_device_fence(LintelVGpu *g,uint32_t ctx,uint32_t ring,uint64_t cookie) {
    if(!g) return 0;
    pthread_mutex_lock(&g->mutex);
    int result=g->device ? lintel_device_signal_fence(g->device,ctx,ring,cookie) : 0;
    pthread_mutex_unlock(&g->mutex);
    if(result && g->device) {
        atomic_fetch_or_explicit(&g->work_pending,1u<<4,memory_order_release);
        hv_machine_wake(g->virtio.m);
    }
    return result;
}
int lintel_vgpu_unbind_device(LintelVGpu *g) {
    if(!g) return -1;
    pthread_mutex_lock(&g->mutex);
    if(!g->device || g->virtio.reset_blocked || g->virtio.status ||
       g->virtio.q[0].enabled || g->virtio.q[1].enabled) {
        pthread_mutex_unlock(&g->mutex);return -1;
    }
    g->device=NULL;g->aperture=NULL;g->virtio.prepare_reset=NULL;
    pthread_mutex_unlock(&g->mutex);return 0;
}
