/* SPDX-License-Identifier: GPL-2.0-or-later
 * Real guest memory instruction emulation and real aperture; MMU and physical
 * bus glue are stubs. This is not a renderer or a hardware GPU test. */
#include "machine.h"
#include "memop.h"
#include "mmu.h"
#include "aperture.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static LintelGpuAperture aperture;
static uint32_t *memory;
static uint32_t fault;
static int legacy_mmio;
int hv_tlb_tmajor;
uint32_t hv_mmu_access(HvCpu *c,uint64_t va,HvAccess a,int el,uint64_t *pa) {(void)c;(void)a;(void)el;*pa=va;return 0;}
HvRam *hv_ram_lookup(HvMachine *m,uint64_t p) {(void)m;(void)p;return NULL;}
void *hv_phys_ptr(HvMachine *m,uint64_t p,uint64_t n) {(void)m;(void)p;(void)n;return NULL;}
void hv_invalidate_code(HvMachine *m,uint64_t p) {(void)m;(void)p;}
void hv_raise_abort(HvCpu *c,int i,uint64_t va,uint32_t f,int w,int s,uint64_t pc) {(void)c;(void)i;(void)va;(void)w;(void)s;(void)pc;fault=f;}
void hv_raise_undef(HvCpu *c,uint64_t pc) {(void)c;(void)pc;fault=999;}
int hv_phys_compare_exchange(HvMachine *m,uint64_t pa,unsigned n,uint64_t *e,uint64_t d) {
    (void)m;if(legacy_mmio) return 0;
    int r=lintel_aperture_compare_exchange(&aperture,pa,n,e,d);return r<0?-1:1;
}
int hv_phys_read(HvMachine *m,uint64_t pa,void *p,unsigned n) {
    (void)m;uint64_t v=lintel_aperture_read(&aperture,pa,n);memcpy(p,&v,n);return 0;
}
int hv_phys_write(HvMachine *m,uint64_t pa,const void *p,unsigned n) {
    (void)m;uint64_t v=0;memcpy(&v,p,n);lintel_aperture_write(&aperture,pa,v,n);return 0;
}
static void *renderer(void *x) {(void)x;for(int i=0;i<100000;i++) __atomic_fetch_add(memory,1,__ATOMIC_SEQ_CST);return NULL;}
static void kind(uint32_t insn,HvMemKind k) {HvMemOp o;assert(!hv_mem_decode(insn,&o) && o.kind==k);}
int main(void) {
    HvMachine *m=aligned_alloc(_Alignof(HvMachine),sizeof *m);HvCpu *c=aligned_alloc(_Alignof(HvCpu),sizeof *c);assert(m && c);memset(m,0,sizeof *m);memset(c,0,sizeof *c);memory=calloc(1,4096);assert(m && c && memory);
    c->m=m;c->el=1;m->watch_va=1;uint64_t generation;
    assert(!lintel_aperture_init(&aperture,4096));
    assert(!lintel_aperture_install(&aperture,1,0,memory,4096,4096,&generation));
    /* Actual Arm64 opcodes: x0 is aperture base; registers x1,x2 are operands. */
    const uint32_t cas=0x88a17c02,ldadd=0xb8210002,ldxr=0x885f7c02,stxr=0x88037c04;
    kind(cas,HV_MEM_CAS);kind(ldadd,HV_MEM_ATOMIC);kind(ldxr,HV_MEM_EXCL);kind(stxr,HV_MEM_EXCL);
    *memory=7;c->x[1]=7;c->x[2]=9;assert(!hv_mem_emulate(c,cas,0) && c->x[1]==7 && *memory==9);
    c->x[1]=7;c->x[2]=11;assert(!hv_mem_emulate(c,cas,0) && c->x[1]==9 && *memory==9);
    c->x[1]=5;assert(!hv_mem_emulate(c,ldadd,0) && c->x[2]==9 && *memory==14);
    assert(!hv_mem_emulate(c,ldxr,0) && c->x[2]==14);
    __atomic_store_n(memory,15,__ATOMIC_SEQ_CST);c->x[4]=19;
    assert(!hv_mem_emulate(c,stxr,0) && c->x[3]==1 && *memory==15);
    assert(!hv_mem_emulate(c,ldxr,0));assert(!hv_mem_emulate(c,stxr,0) && c->x[3]==0 && *memory==19);
    /* 32-bit register pair CASP and exclusive pairs operate as one 64-bit
     * compare/exchange. Unsupported 128-bit device operations fail closed. */
    const uint32_t casp32=0x08227c04,casp64=0x48227c04;
    const uint32_t ldxp32=0x887f0c02,stxp32=0x88240c02;
    const uint32_t ldxp64=0xc87f0c02,stxp64=0xc8240c02;
    kind(casp32,HV_MEM_CASP);kind(casp64,HV_MEM_CASP);
    kind(ldxp32,HV_MEM_EXCL);kind(stxp32,HV_MEM_EXCL);
    kind(ldxp64,HV_MEM_EXCL);kind(stxp64,HV_MEM_EXCL);
    lintel_aperture_write(&aperture,0,((uint64_t)20<<32)|10,8);
    c->x[2]=10;c->x[3]=20;c->x[4]=30;c->x[5]=40;
    assert(!hv_mem_emulate(c,casp32,0) && c->x[2]==10 && c->x[3]==20 &&
           lintel_aperture_read(&aperture,0,8)==(((uint64_t)40<<32)|30));
    assert(!hv_mem_emulate(c,ldxp32,0) && c->x[2]==30 && c->x[3]==40);
    c->x[2]=50;c->x[3]=60;
    assert(!hv_mem_emulate(c,stxp32,0) && c->x[4]==0 &&
           lintel_aperture_read(&aperture,0,8)==(((uint64_t)60<<32)|50));
    fault=0;assert(hv_mem_emulate(c,casp64,0)==1 && fault==HV_FSC_EXTERNAL);
    fault=0;assert(!hv_mem_emulate(c,ldxp64,0));
    assert(hv_mem_emulate(c,stxp64,0)==1 && fault==HV_FSC_EXTERNAL);
    /* The callback is optional: other existing MMIO keeps its old behavior. */
    legacy_mmio=1;*memory=7;c->x[1]=7;c->x[2]=11;
    assert(!hv_mem_emulate(c,cas,0) && c->x[1]==7 && *memory==11);
    c->x[1]=3;assert(!hv_mem_emulate(c,ldadd,0) && c->x[2]==11 && *memory==14);
    legacy_mmio=0;
    __atomic_store_n(memory,0,__ATOMIC_SEQ_CST);c->x[1]=1;pthread_t t;assert(!pthread_create(&t,NULL,renderer,NULL));
    for(int i=0;i<100000;i++) assert(!hv_mem_emulate(c,ldadd,0));
    assert(!pthread_join(t,NULL) && __atomic_load_n(memory,__ATOMIC_SEQ_CST)==200000);
    assert(!lintel_aperture_remove(&aperture,1,generation));fault=0;
    assert(hv_mem_emulate(c,cas,0)==1 && fault==HV_FSC_EXTERNAL);
    free(memory);free(c);free(m);puts("PASS: guest CAS/LDADD/LDXR/STXR, fault and 100000 concurrent renderer operations (stub bus)");
}
