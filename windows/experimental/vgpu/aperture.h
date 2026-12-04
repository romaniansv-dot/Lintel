/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_GPU_APERTURE_H
#define LINTEL_GPU_APERTURE_H
#include <stddef.h>
#include <stdint.h>
#define LINTEL_APERTURE_SLOTS 128u
#define LINTEL_APERTURE_PAGE 4096u
#define LINTEL_APERTURE_MAX (1024u*1024u*1024u)
typedef struct {
    uint32_t resource;
    uint64_t offset,size,span,generation;
    uint8_t *host;
} LintelApertureMap;
typedef struct {
    uint64_t size,next_generation;
    LintelApertureMap maps[LINTEL_APERTURE_SLOTS];
} LintelGpuAperture;
/* Zero initialize once. All operations, including MMIO access and backend
 * unmap, must be serialized by the owning device lock. This object borrows
 * pointers: installing does not allocate/copy memory or extend its lifetime. */
int lintel_aperture_init(LintelGpuAperture *,uint64_t size);
int lintel_aperture_install(LintelGpuAperture *,uint32_t resource,uint64_t offset,
                            void *host,uint64_t size,uint64_t mapped_size,
                            uint64_t *generation);
/* Reject stale cleanup for an ID that has since been mapped again. Remove
 * the aperture entry BEFORE the renderer unmaps/frees the host pointer. */
int lintel_aperture_remove(LintelGpuAperture *,uint32_t resource,uint64_t generation);
void lintel_aperture_reset(LintelGpuAperture *);
/* Scalar little-endian PCI/MMIO access, widths 1/2/4/8. Holes/padding and
 * accesses crossing a mapping return all ones or ignore writes. Aligned
 * accesses use acquire/release host atomics for shared command-ring words.
 * Unaligned accesses are bytewise and are not guaranteed word-atomic. */
uint64_t lintel_aperture_read(LintelGpuAperture *,uint64_t offset,unsigned width);
void lintel_aperture_write(LintelGpuAperture *,uint64_t offset,uint64_t value,unsigned width);
/* True atomic compare/exchange against the renderer's shared host memory.
 * Returns 1 on exchange, 0 on comparison failure (updates expected), -1 on
 * invalid, unmapped or unaligned access. Mapping changes and this operation
 * must use the same owner lock; the renderer may access the bytes concurrently. */
int lintel_aperture_compare_exchange(LintelGpuAperture *,uint64_t offset,unsigned width,
                                     uint64_t *expected,uint64_t desired);
#endif
