/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../host/winvm_ram_lifetime.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
static HvWinVmRamLifetime race;
static atomic_uint winners;
static void *begin(void *arg) {
    (void)arg;
    if(hv_winvm_ram_begin(&race)) atomic_fetch_add(&winners,1);
    return NULL;
}
int main(void) {
    HvWinVmRamLifetime life={0},failed={0};
    assert(!hv_winvm_ram_ready(&life));
    assert(!hv_winvm_ram_publish(&life));
    assert(hv_winvm_ram_begin(&life));
    assert(!hv_winvm_ram_begin(&life));
    assert(!hv_winvm_ram_ready(&life));
    assert(hv_winvm_ram_publish(&life));
    assert(hv_winvm_ram_ready(&life));
    assert(!hv_winvm_ram_publish(&life));
    assert(!hv_winvm_ram_begin(&life));
    assert(hv_winvm_ram_begin(&failed));
    assert(!hv_winvm_ram_ready(&failed));
    assert(!hv_winvm_ram_begin(&failed));
    pthread_t threads[16];
    for(unsigned i=0;i<16;i++) assert(!pthread_create(threads+i,NULL,begin,NULL));
    for(unsigned i=0;i<16;i++) assert(!pthread_join(threads[i],NULL));
    assert(atomic_load(&winners)==1);
    assert(hv_winvm_ram_publish(&race));
    uint8_t ram[64]={0};void *p=(void *)1;
    assert(!hv_winvm_ram_range(0x1000,64,ram,0,0x1000,64,&p) && p==ram);
    assert(!hv_winvm_ram_range(0x1000,64,ram,0,0x103f,1,&p) && p==ram+63);
    assert(!hv_winvm_ram_range(0x1000,64,ram,0,0x1010,16,&p) && p==ram+16);
    assert(hv_winvm_ram_range(0x1000,64,ram,1,0x1000,1,&p)==-EACCES && !p);
    assert(hv_winvm_ram_range(0x1000,64,ram,0,0x0fff,1,&p)==-EFAULT && !p);
    assert(hv_winvm_ram_range(0x1000,64,ram,0,0x1040,1,&p)==-EFAULT && !p);
    assert(hv_winvm_ram_range(0x1000,64,ram,0,0x103f,2,&p)==-EFAULT && !p);
    assert(hv_winvm_ram_range(0x1000,64,ram,0,0x1000,65,&p)==-EFAULT && !p);
    assert(hv_winvm_ram_range(0x1000,64,ram,0,UINT64_MAX,2,&p)==-EOVERFLOW && !p);
    assert(hv_winvm_ram_range(UINT64_MAX-7,16,ram,0,UINT64_MAX-7,1,&p)==-EOVERFLOW && !p);
    assert(hv_winvm_ram_range(0,64,(void *)(UINTPTR_MAX-7),0,8,1,&p)==-EOVERFLOW && !p);
    assert(hv_winvm_ram_range(0,64,(void *)(UINTPTR_MAX-7),0,0,16,&p)==-EOVERFLOW && !p);
    assert(hv_winvm_ram_range(0,64,ram,0,0,0,&p)==-EINVAL && !p);
    assert(hv_winvm_ram_range(0,0,ram,0,0,1,&p)==-EINVAL && !p);
    assert(hv_winvm_ram_range(0,64,NULL,0,0,1,&p)==-EINVAL && !p);
    assert(hv_winvm_ram_range(0,64,ram,0,0,1,NULL)==-EINVAL);
    puts("PASS: process-owned RAM publication, 16-thread one-create race and writable-range boundaries");
}
