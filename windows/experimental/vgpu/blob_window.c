/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "blob_window.h"
#include <errno.h>
static int pin_ram(void *opaque,uint64_t address,size_t length,void **host,void **lease) {
    LintelBlobWindow *w=opaque;return w->pin(w->pin_opaque,address,length,host,lease);
}
static void unpin_ram(void *opaque,void *lease) {
    LintelBlobWindow *w=opaque;w->unpin(w->pin_opaque,lease);
}
static int install(void *opaque,uint64_t offset,void *host,uint64_t size,uint32_t info) {
    LintelBlobWindow *w=opaque;
    if(info>3) return -ENOTSUP;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++) if(!w->maps[i].active) {
        uint64_t generation;
        if(lintel_aperture_install(w->aperture,i+1,offset,host,size,size,&generation)) return -EINVAL;
        w->maps[i].offset=offset;w->maps[i].size=size;
        w->maps[i].generation=generation;w->maps[i].active=1;return 0;
    }
    return -ENOSPC;
}
static int remove_mapping(void *opaque,uint64_t offset,uint64_t size) {
    LintelBlobWindow *w=opaque;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++)
        if(w->maps[i].active && w->maps[i].offset==offset && w->maps[i].size==size) {
            if(lintel_aperture_remove(w->aperture,i+1,w->maps[i].generation)) return -ESTALE;
            w->maps[i].active=0;return 0;
        }
    return -ENOENT;
}
int lintel_blob_window_memory(LintelBlobWindow *w,LintelGpuAperture *a,void *opaque,
                              int (*pin)(void *,uint64_t,size_t,void **,void **),
                              void (*unpin)(void *,void *),NbMemory *out) {
    if(!w || w->aperture || !a || !a->size || !pin || !unpin || !out) return -EINVAL;
    for(unsigned i=0;i<LINTEL_APERTURE_SLOTS;i++) if(a->maps[i].resource) return -EBUSY;
    w->aperture=a;w->pin_opaque=opaque;w->pin=pin;w->unpin=unpin;
    *out=(NbMemory){.opaque=w,.pin=pin_ram,.unpin=unpin_ram,
        .aperture_install=install,.aperture_remove=remove_mapping,
        .aperture_size=a->size,.alignment=LINTEL_APERTURE_PAGE};
    return 0;
}

int lintel_blob_window_matches(const LintelBlobWindow *w,const NbMemory *m) {
    return w && w->aperture && w->pin && w->unpin && m && m->opaque==w &&
        m->pin==pin_ram && m->unpin==unpin_ram && m->aperture_install==install &&
        m->aperture_remove==remove_mapping && m->aperture_size==w->aperture->size &&
        m->alignment==LINTEL_APERTURE_PAGE;
}
