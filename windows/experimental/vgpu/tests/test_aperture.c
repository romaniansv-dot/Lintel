/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "aperture.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *data;
static unsigned cases;
static void *renderer_reader(void *unused) {
    (void)unused;
    /* Simulates a renderer consuming a shared command-ring publication word,
     * not another frontend caller mutating the aperture's mapping table. */
    for(;;) {
        uint32_t tail=__atomic_load_n((uint32_t *)(data+8),__ATOMIC_ACQUIRE);
        uint64_t payload=__atomic_load_n((uint64_t *)data,__ATOMIC_RELAXED);
        assert(payload>=tail && payload<=100000);
        if(tail==100000) return NULL;
    }
}
static void *renderer_increment(void *unused) {
    (void)unused;
    for(unsigned i=0;i<100000;i++) __atomic_fetch_add((uint32_t *)data,1,__ATOMIC_SEQ_CST);
    return NULL;
}
int main(void) {
    LintelGpuAperture a={0};uint64_t generation=0,other=0;
    data=malloc(8192);assert(data && !((uintptr_t)data&7));memset(data,0,8192);
    assert(lintel_aperture_init(NULL,4096)<0 && lintel_aperture_init(&a,0)<0 &&
           lintel_aperture_init(&a,6000)<0 && lintel_aperture_init(&a,2ULL*LINTEL_APERTURE_MAX)<0);cases++;
    assert(!lintel_aperture_init(&a,1024*1024) && lintel_aperture_init(&a,1024*1024)<0);cases++;
    assert(lintel_aperture_install(&a,0,0,data,8,8192,&generation)<0 &&
           lintel_aperture_install(&a,7,0,NULL,8,8192,&generation)<0 &&
           lintel_aperture_install(&a,7,0,data+1,8,8192,&generation)<0);cases++;
    assert(lintel_aperture_install(&a,7,1,data,8,8192,&generation)<0 &&
           lintel_aperture_install(&a,7,0,data,8192,8191,&generation)<0 &&
           lintel_aperture_install(&a,7,0,data,0,8192,&generation)<0);cases++;
    assert(lintel_aperture_install(&a,7,0,(void *)(UINTPTR_MAX-7),8192,8192,&generation)<0 &&
           lintel_aperture_install(&a,7,UINT64_MAX-4095,data,8,8192,&generation)<0);cases++;
    assert(!lintel_aperture_install(&a,7,4096,data,4097,8192,&generation) && generation);cases++;
    assert(lintel_aperture_install(&a,7,16384,data,8,8192,&other)<0 &&
           lintel_aperture_install(&a,8,8192,data,8,8192,&other)<0);cases++;
    lintel_aperture_write(&a,4096,0x1122334455667788ULL,8);
    assert(data[0]==0x88 && data[7]==0x11 && lintel_aperture_read(&a,4096,8)==0x1122334455667788ULL);cases++;
    lintel_aperture_write(&a,4098,0xaabb,2);assert(lintel_aperture_read(&a,4098,2)==0xaabb);cases++;
    lintel_aperture_write(&a,4097,0x0102030405060708ULL,8);
    assert(lintel_aperture_read(&a,4097,8)==0x0102030405060708ULL && data[1]==8 && data[8]==1);cases++;
    assert(lintel_aperture_read(&a,8192,1)==0 && lintel_aperture_read(&a,8193,1)==UINT64_MAX &&
           lintel_aperture_read(&a,8190,4)==UINT64_MAX);cases++;
    uint8_t saved=data[4096];lintel_aperture_write(&a,8192,UINT64_MAX,8);assert(data[4096]==saved);cases++;
    assert(lintel_aperture_read(&a,0,1)==UINT64_MAX && lintel_aperture_read(&a,UINT64_MAX,8)==UINT64_MAX &&
           lintel_aperture_read(&a,4096,3)==UINT64_MAX && lintel_aperture_read(&a,4096,0)==UINT64_MAX);cases++;
    assert(lintel_aperture_remove(&a,7,generation+1)<0 && lintel_aperture_read(&a,4096,1)==data[0]);cases++;
    assert(!lintel_aperture_remove(&a,7,generation) && lintel_aperture_read(&a,4096,8)==UINT64_MAX);cases++;
    assert(!lintel_aperture_install(&a,7,0,data,8192,8192,&other) && other>generation &&
           lintel_aperture_remove(&a,7,generation)<0);cases++;
    generation=other;lintel_aperture_reset(&a);
    assert(lintel_aperture_read(&a,0,8)==UINT64_MAX && a.next_generation==generation);cases++;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++)
        assert(!lintel_aperture_install(&a,i+1,(uint64_t)i*4096,data,8,8192,&other));
    assert(lintel_aperture_install(&a,129,524288,data,8,8192,&other)<0);cases++;
    assert(!lintel_aperture_remove(&a,64,a.maps[63].generation) &&
           !lintel_aperture_install(&a,129,524288,data,8,8192,&other));cases++;
    lintel_aperture_reset(&a);assert(!lintel_aperture_install(&a,1,a.size-4096,data,4096,8192,&other));
    assert(lintel_aperture_read(&a,a.size-1,1)==data[4095] && lintel_aperture_read(&a,a.size-1,2)==UINT64_MAX);cases++;
    lintel_aperture_reset(&a);assert(!lintel_aperture_install(&a,1,0,data,8192,8192,&other));
    memset(data,0,8192);pthread_t reader;assert(!pthread_create(&reader,NULL,renderer_reader,NULL));
    for(uint32_t i=1;i<=100000;i++) {
        lintel_aperture_write(&a,0,i,8);lintel_aperture_write(&a,8,i,4);
    }
    assert(!pthread_join(reader,NULL));cases++;
    /* Both sides contend on the same host word: a frontend mutex cannot
     * serialize the renderer, so this must use a real atomic exchange. */
    __atomic_store_n((uint32_t *)data,0,__ATOMIC_SEQ_CST);
    pthread_t worker;assert(!pthread_create(&worker,NULL,renderer_increment,NULL));
    for(unsigned i=0;i<100000;i++) {
        uint64_t expected=0;
        for(;;) {
            uint64_t before=expected;
            int exchanged=lintel_aperture_compare_exchange(&a,0,4,&expected,before+1);
            assert(exchanged>=0);
            if(exchanged) break;
        }
    }
    assert(!pthread_join(worker,NULL));
    assert(__atomic_load_n((uint32_t *)data,__ATOMIC_SEQ_CST)==200000);cases++;
    for(unsigned width=1;width<=8;width*=2) {
        lintel_aperture_write(&a,16,7,width);uint64_t e=8;
        assert(lintel_aperture_compare_exchange(&a,16,width,&e,9)==0 && e==7);
        assert(lintel_aperture_compare_exchange(&a,16,width,&e,9)==1);
        assert(lintel_aperture_read(&a,16,width)==9);
    }cases++;
    uint64_t e=1;
    assert(lintel_aperture_compare_exchange(&a,1,4,&e,2)<0 &&
           lintel_aperture_compare_exchange(&a,8192,4,&e,2)<0 &&
           lintel_aperture_compare_exchange(&a,0,16,&e,2)<0 &&
           lintel_aperture_compare_exchange(&a,0,4,NULL,2)<0);cases++;
    a.next_generation=UINT64_MAX;
    assert(lintel_aperture_install(&a,2,8192,data,8,8192,&other)<0);
    lintel_aperture_reset(&a);assert(lintel_aperture_install(&a,1,0,data,8,8192,&other)<0);cases++;
    free(data);
    printf("PASS: %u shared-aperture mapping/access cases (including 100000 cross-thread publications)\n",cases);
    return 0;
}
