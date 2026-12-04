/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_BLOB_WINDOW_H
#define LINTEL_BLOB_WINDOW_H
#include "aperture.h"
#include "../neptune/blob_resources.h"
typedef struct {
    LintelGpuAperture *aperture;
    void *pin_opaque;
    int (*pin)(void *,uint64_t,size_t,void **,void **);
    void (*unpin)(void *,void *);
    struct {uint64_t offset,size,generation;int active;} maps[LINTEL_APERTURE_SLOTS];
} LintelBlobWindow;
/* Zero-initialize window once; aperture must be initialized and empty.
 * This adapter connects NbStore's transactional mapping callbacks to scalar
 * guest-window access. Caller supplies real writable-RAM pin/unpin callbacks;
 * they must keep every lease stable until released. No raw guest pinning is
 * assumed, no PCI BAR or 3D feature is registered here.
 * All operations use the same device lock/event loop. Keep window, aperture
 * and pin callbacks alive until nb_close SUCCEEDS. Never reset the aperture
 * separately while a store owns mappings; nb_reset must revoke them first. */
int lintel_blob_window_memory(LintelBlobWindow *,LintelGpuAperture *,void *pin_opaque,
                              int (*pin)(void *,uint64_t,size_t,void **,void **),
                              void (*unpin)(void *,void *),NbMemory *out);
/* Check that a memory descriptor is exactly this window's adapter. */
int lintel_blob_window_matches(const LintelBlobWindow *,const NbMemory *);
#endif
