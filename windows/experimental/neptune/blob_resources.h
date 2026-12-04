/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_NEPTUNE_BLOB_RESOURCES_H
#define LINTEL_NEPTUNE_BLOB_RESOURCES_H
#include <stdint.h>
#include <stddef.h>
#include <sys/uio.h>
#define NB_MAX_RESOURCES 64u
#define NB_MAX_CONTEXTS 32u
#define NB_MAX_IOVS 256u
#define NB_RESOURCE_LIMIT (UINT64_C(64)*1024*1024)
#define NB_TOTAL_LIMIT (UINT64_C(128)*1024*1024)
/* Values match virgl public blob constants. GUEST_VRAM is not supported. */
#define NB_MEM_GUEST 1u
#define NB_MEM_HOST3D 2u
#define NB_MEM_HOST3D_GUEST 3u
#define NB_MAPPABLE 1u
#define NB_SHAREABLE 2u
#define NB_CROSS_DEVICE 4u
typedef uint64_t NbToken;
typedef struct { uint64_t address, length; } NbGuestSpan;
typedef struct {
    uint32_t res_handle, ctx_id, blob_mem, blob_flags;
    uint64_t blob_id, size;
    const struct iovec *iovecs;
    uint32_t num_iovs;
} NbCreateArgs;
typedef struct {
    int (*create)(const NbCreateArgs *);
    void (*unref)(uint32_t);
    void (*attach)(int, int);
    void (*detach)(int, int);
    int (*map)(uint32_t, void **, uint64_t *);
    int (*unmap)(uint32_t);
    int (*map_info)(uint32_t, uint32_t *);
    int (*context_create)(uint32_t, uint32_t, uint32_t, const char *);
    void (*context_destroy)(uint32_t);
} NbApi;
/* pin must validate the entire writable RAM range and keep it stable until
 * unpin, including across guest RAM remaps. On failure it acquires nothing.
 * aperture_install/remove are transactional: failure changes nothing; success
 * remove revokes ALL guest access before returning. Neither may re-enter.
 * NULL lease is valid. All calls on the serialized renderer owner event loop. */
typedef struct {
    void *opaque;
    int (*pin)(void *, uint64_t, size_t, void **, void **);
    void (*unpin)(void *, void *);
    int (*aperture_install)(void *, uint64_t, void *, uint64_t, uint32_t);
    int (*aperture_remove)(void *, uint64_t, uint64_t);
    uint64_t aperture_size, alignment;
} NbMemory;
typedef struct NbStore NbStore;
/* Returns negative errno for validation, positive OR negative backend errors
 * unchanged. Zero is success, never evidence of GPU execution. */
int nb_open(NbStore **out, const NbApi *, const NbMemory *);
int nb_open_virgl(NbStore **out, const NbMemory *); /* optional blob_virgl.c */
int nb_context_create(NbStore *, uint32_t id, NbToken *out);
/* Named variant; copies name for the synchronous native create call. */
int nb_context_create_named(NbStore *, uint32_t id, const char *, size_t, NbToken *out);
int nb_context_destroy(NbStore *, NbToken);
int nb_create(NbStore *, uint32_t id, NbToken context, uint32_t mem,
              uint32_t flags, uint64_t blob_id, uint64_t size,
              const NbGuestSpan *, uint32_t count, NbToken *out);
int nb_attach(NbStore *, NbToken context, NbToken resource);
int nb_detach(NbStore *, NbToken context, NbToken resource);
/* offset is relative to the host-visible aperture. No raw pointer escapes. */
int nb_map(NbStore *, NbToken resource, uint64_t offset, uint32_t *map_info);
int nb_unmap(NbStore *, NbToken resource);
int nb_unref(NbStore *, NbToken resource);
/* Maps a HOST3D+SHAREABLE object only for the duration of the synchronous
 * visitor. This does not require the guest MAPPABLE flag. cleanup_failed is
 * set if renderer unmap failed and the store must retain the mapping. */
int nb_visit_shareable(NbStore *, NbToken resource,
                       int (*visit)(void *, const void *, uint64_t),
                       void *opaque, int *cleanup_failed);
/* Cleanup can fail: mappings, pins, tokens, and contexts remain owned for retry.
 * Call before renderer reset/cleanup or bridge context destruction. Never free
 * RAM/aperture or reset the renderer after a failed cleanup. Quiesce in-flight
 * guest work first: this module is not a fence or GPU-completion mechanism. */
int nb_reset(NbStore *);
int nb_close(NbStore **);
#endif
