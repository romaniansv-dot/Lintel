/* SPDX-License-Identifier: GPL-2.0-or-later
 * Real CPU memory emulation, physical MMIO, PCI dispatch and GPU BAR callbacks.
 * Only the MMU, GIC, JIT and native GPU are mocked. Linux build replaces the
 * unrelated Arm SEV wake instruction in a temporary machine.c copy with a NOP. */
#include "machine.h"
#include "memop.h"
#include "mmu.h"
#include "vgpu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int hv_tlb_tmajor;
static uint32_t fault;
static uint32_t *renderer_word;
static void *renderer_increment(void *unused){(void)unused;for(int i=0;i<10000;i++) __atomic_fetch_add(renderer_word,1,__ATOMIC_SEQ_CST);return NULL;}
void hv_jit_write(HvJitRegion *r,uint32_t *p,const void *s,size_t n){(void)r;(void)p;(void)s;(void)n;assert(0);}
void hv_jit_finish(HvJitRegion *r,uint32_t *p,size_t n){(void)r;(void)p;(void)n;assert(0);}
uint32_t hv_mmu_access(HvCpu*c,uint64_t va,HvAccess a,int el,uint64_t *pa){(void)c;(void)a;(void)el;*pa=va;return 0;}
void hv_raise_abort(HvCpu*c,int i,uint64_t va,uint32_t f,int w,int s,uint64_t pc){(void)c;(void)i;(void)va;(void)w;(void)s;(void)pc;fault=f;}
void hv_raise_undef(HvCpu*c,uint64_t pc){(void)c;(void)pc;assert(0);}
void hv_gicv3_set_irq(HvGic*g,int i,int l){(void)g;(void)i;(void)l;}
void hv_gicv3_pend(HvGic*g,int i){(void)g;(void)i;}
void hv_gicv3_its_msi(HvGicIts*g,uint32_t d,uint32_t e){(void)g;(void)d;(void)e;}
void hv_ijc_reset(HvCpu*c,int k){(void)c;(void)k;}
int main(void){
 HvMachine *m=aligned_alloc(_Alignof(HvMachine),sizeof *m);HvCpu *c=aligned_alloc(_Alignof(HvCpu),sizeof *c);assert(m && c);memset(m,0,sizeof *m);memset(c,0,sizeof *c);uint32_t *shared=calloc(1,4096);assert(m&&c&&shared);
 pthread_mutex_init(&m->dev_mu,NULL);m->watch_va=1;c->m=m;c->el=1;c->x[0]=0x10001000;
 HvPcie *bus=hv_pcie_create(m,NULL,0x20000000,0x100000,0x10000000,0x100000,32);assert(bus);
 LintelVGpu *gpu=lintel_vgpu_create(m,bus,800,600,NULL);assert(gpu);
 /* Controller itself is deliberately a test placeholder; no queue is used. */
 assert(!lintel_vgpu_bind_device_for_bringup(gpu,(LintelDeviceControl *)(uintptr_t)1));
 LintelGpuAperture a={0};uint64_t gen;assert(!lintel_aperture_init(&a,4096));assert(!lintel_vgpu_attach_aperture_for_bringup(gpu,&a));
 assert(!lintel_aperture_install(&a,1,0,shared,4096,4096,&gen));
 HvVirtio *v=lintel_vgpu_transport(gpu);uint32_t bar=0x10001004;memcpy(v->pci.config+0x18,&bar,4);v->pci.config[4]=2;
 *shared=9;c->x[1]=5;assert(!hv_mem_emulate(c,0xb8210002,0));assert(c->x[2]==9 && *shared==14);
 c->x[1]=14;c->x[2]=30;assert(!hv_mem_emulate(c,0x88a17c02,0));assert(c->x[1]==14 && *shared==30);
 __atomic_store_n(shared,0,__ATOMIC_SEQ_CST);renderer_word=shared;c->x[1]=1;pthread_t t;
 assert(!pthread_create(&t,NULL,renderer_increment,NULL));
 for(int i=0;i<10000;i++) assert(!hv_mem_emulate(c,0xb8210002,0));
 assert(!pthread_join(t,NULL) && __atomic_load_n(shared,__ATOMIC_SEQ_CST)==20000);
 uint64_t e=0;assert(hv_phys_compare_exchange(m,c->x[0],16,&e,0)<0);
 /* 64-bit BAR in the high PCI window uses a distinct dispatch callback. */
 hv_pcie_add_high_mmio(bus,0x100000000ULL,0x100000);
 bar=0x1004;uint32_t high=1;memcpy(v->pci.config+0x18,&bar,4);memcpy(v->pci.config+0x1c,&high,4);
 c->x[0]=0x100001000ULL;c->x[1]=20000;c->x[2]=42;
 assert(!hv_mem_emulate(c,0x88a17c02,0) && c->x[1]==20000 && *shared==42);
 assert(!lintel_aperture_remove(&a,1,gen));fault=0;
 assert(hv_mem_emulate(c,0x88a17c02,0)==1 && fault==HV_FSC_EXTERNAL);assert(!lintel_vgpu_unbind_device(gpu));bus->dev[v->pci.slot]=NULL;lintel_vgpu_destroy(gpu);
 pthread_mutex_destroy(&m->dev_mu);free(bus);free(shared);free(c);free(m);puts("PASS: guest atomics through real MMIO, low/high PCI and GPU BAR (native renderer mocked)");
}
