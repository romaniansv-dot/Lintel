/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "aperture.h"
#include <limits.h>
#include <string.h>
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error This Apple ARM64 GPU aperture requires a little-endian host
#endif
int lintel_aperture_init(LintelGpuAperture *a,uint64_t size) {
    if(!a || a->size || size<LINTEL_APERTURE_PAGE || size>LINTEL_APERTURE_MAX || (size&(size-1))) return -1;
    a->size=size;return 0;
}
int lintel_aperture_install(LintelGpuAperture *a,uint32_t resource,uint64_t offset,
                            void *host,uint64_t size,uint64_t mapped_size,uint64_t *generation) {
    if(!a || !a->size || !resource || !host || !generation || !size ||
       size>SIZE_MAX || mapped_size<size || (offset&(LINTEL_APERTURE_PAGE-1)) ||
       ((uintptr_t)host&7) || (uintptr_t)host>UINTPTR_MAX-size ||
       size>UINT64_MAX-(LINTEL_APERTURE_PAGE-1) || a->next_generation==UINT64_MAX) return -1;
    uint64_t span=(size+LINTEL_APERTURE_PAGE-1)&~(uint64_t)(LINTEL_APERTURE_PAGE-1);
    if(offset>a->size || span>a->size-offset) return -1;
    LintelApertureMap *slot=NULL;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++) {
        LintelApertureMap *m=&a->maps[i];
        if(!m->resource) {if(!slot) slot=m;continue;}
        if(m->resource==resource || (offset<m->offset+m->span && m->offset<offset+span)) return -1;
    }
    if(!slot) return -1;
    *slot=(LintelApertureMap){.resource=resource,.offset=offset,.size=size,.span=span,
                             .generation=++a->next_generation,.host=host};
    *generation=slot->generation;return 0;
}
int lintel_aperture_remove(LintelGpuAperture *a,uint32_t resource,uint64_t generation) {
    if(!a || !resource || !generation) return -1;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++) {
        LintelApertureMap *m=&a->maps[i];
        if(m->resource==resource && m->generation==generation) {memset(m,0,sizeof *m);return 0;}
    }
    return -1;
}
void lintel_aperture_reset(LintelGpuAperture *a) {if(a) memset(a->maps,0,sizeof a->maps);}
static uint8_t *lookup(LintelGpuAperture *a,uint64_t offset,unsigned width) {
    if(!a || (width!=1 && width!=2 && width!=4 && width!=8) || offset>a->size || width>a->size-offset) return NULL;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++) {
        LintelApertureMap *m=&a->maps[i];
        if(m->resource && offset>=m->offset && offset-m->offset<=m->size && width<=m->size-(offset-m->offset))
            return m->host+(size_t)(offset-m->offset);
    }
    return NULL;
}
uint64_t lintel_aperture_read(LintelGpuAperture *a,uint64_t offset,unsigned width) {
    uint8_t *p=lookup(a,offset,width);if(!p) return UINT64_MAX;
    if(!((uintptr_t)p&(width-1))) {
        switch(width) {
        case 1:return __atomic_load_n(p,__ATOMIC_ACQUIRE);
        case 2:return __atomic_load_n((uint16_t *)p,__ATOMIC_ACQUIRE);
        case 4:return __atomic_load_n((uint32_t *)p,__ATOMIC_ACQUIRE);
        case 8:return __atomic_load_n((uint64_t *)p,__ATOMIC_ACQUIRE);
        }
    }
    uint64_t value=0;
    for(unsigned i=0;i<width;i++) value|=(uint64_t)__atomic_load_n(p+i,__ATOMIC_RELAXED)<<(8*i);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);return value;
}
void lintel_aperture_write(LintelGpuAperture *a,uint64_t offset,uint64_t value,unsigned width) {
    uint8_t *p=lookup(a,offset,width);if(!p) return;
    if(!((uintptr_t)p&(width-1))) {
        switch(width) {
        case 1:__atomic_store_n(p,(uint8_t)value,__ATOMIC_RELEASE);return;
        case 2:__atomic_store_n((uint16_t *)p,(uint16_t)value,__ATOMIC_RELEASE);return;
        case 4:__atomic_store_n((uint32_t *)p,(uint32_t)value,__ATOMIC_RELEASE);return;
        case 8:__atomic_store_n((uint64_t *)p,value,__ATOMIC_RELEASE);return;
        }
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    for(unsigned i=0;i<width;i++) __atomic_store_n(p+i,(uint8_t)(value>>(8*i)),__ATOMIC_RELAXED);
}

int lintel_aperture_compare_exchange(LintelGpuAperture *a,uint64_t offset,unsigned width,
                                     uint64_t *expected,uint64_t desired) {
    if(!expected) return -1;
    uint8_t *p=lookup(a,offset,width);
    if(!p || ((uintptr_t)p&(width-1))) return -1;
    switch(width) {
    case 1: {uint8_t e=(uint8_t)*expected;int ok=__atomic_compare_exchange_n(p,&e,(uint8_t)desired,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);*expected=e;return ok;}
    case 2: {uint16_t e=(uint16_t)*expected;int ok=__atomic_compare_exchange_n((uint16_t *)p,&e,(uint16_t)desired,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);*expected=e;return ok;}
    case 4: {uint32_t e=(uint32_t)*expected;int ok=__atomic_compare_exchange_n((uint32_t *)p,&e,(uint32_t)desired,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);*expected=e;return ok;}
    case 8: return __atomic_compare_exchange_n((uint64_t *)p,expected,desired,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);
    default:return -1;
    }
}
