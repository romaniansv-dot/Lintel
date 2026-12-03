/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HV_WINVM_RAM_LIFETIME_H
#define HV_WINVM_RAM_LIFETIME_H
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
/* This is specifically the current single-boot, process-owned WinVM engine.
 * It is NOT a general remappable HvMachine lease/refcount implementation.
 * No reset/reinitialize operation is supplied. Initialization failure also
 * consumes the owner: partially initialized engine globals cannot be reused. */
typedef struct { atomic_uint phase; } HvWinVmRamLifetime;
static inline int hv_winvm_ram_begin(HvWinVmRamLifetime *l) {
    unsigned empty=0;
    return atomic_compare_exchange_strong_explicit(&l->phase,&empty,1,
               memory_order_acq_rel,memory_order_acquire);
}
static inline int hv_winvm_ram_publish(HvWinVmRamLifetime *l) {
    unsigned creating=1;
    return atomic_compare_exchange_strong_explicit(&l->phase,&creating,2,
               memory_order_release,memory_order_relaxed);
}
static inline int hv_winvm_ram_ready(const HvWinVmRamLifetime *l) {
    return atomic_load_explicit(&l->phase,memory_order_acquire)==2;
}
/* Validate one actual contiguous RAM region, never MMIO or cross-region spans.
 * The owner, not this arithmetic helper, must guarantee the mapping lifetime. */
static inline int hv_winvm_ram_range(uint64_t base,uint64_t size,void *host,
                                     int readonly,uint64_t pa,size_t len,void **out) {
    if(!out) return -EINVAL;
    *out=NULL;
    if(!len || !size || !host) return -EINVAL;
    if(readonly) return -EACCES;
    if(size-1>UINT64_MAX-base || (uint64_t)len-1>UINT64_MAX-pa) return -EOVERFLOW;
    if(pa<base || pa-base>=size || (uint64_t)len>size-(pa-base)) return -EFAULT;
    uint64_t offset=pa-base;
    uintptr_t address=(uintptr_t)host;
    if(offset>UINTPTR_MAX-address) return -EOVERFLOW;
    address+=(uintptr_t)offset;
    if(len-1>UINTPTR_MAX-address) return -EOVERFLOW;
    *out=(void *)address;
    return 0;
}
#endif
