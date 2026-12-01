#ifndef HENGEVM_HVSPARSE_H
#define HENGEVM_HVSPARSE_H

#include <stdint.h>

/* A disk image with its holes left out, for moving one to an iPhone: Finder's
   file sharing copies every byte of a sparse file, holes included.
     "HVSPARSE" magic, u64 logical size, then records {u64 offset, u64 length, data}
     until a record with length 0. Little-endian. */

/* Pack src (a sparse raw image) into a NEW dst. Existing destinations are never replaced.
   Both operations reject nonregular/symlink sources and remove partial outputs on failure.
   Images are bounded to 512 GiB. Returns 0 or -1. */
int hv_sparse_pack(const char *src, const char *dst);
/* The same; progress(position, size, opaque) may be NULL. */
int hv_sparse_pack_progress(const char *src, const char *dst, void (*progress)(uint64_t done, uint64_t total, void *opaque), void *opaque);
/* Both: unpack into a sparse file. progress(done, total, opaque) may be NULL. Returns 0 or -1. */
int hv_sparse_unpack(const char *src, const char *dst, void (*progress)(uint64_t done, uint64_t total, void *opaque), void *opaque);

/* Structured failure information; system_errno is meaningful for I/O errors. */
typedef enum {
    HV_SPARSE_NONE = 0, HV_SPARSE_SOURCE_OPEN, HV_SPARSE_BAD_FORMAT,
    HV_SPARSE_SOURCE_READ, HV_SPARSE_DEST_CREATE, HV_SPARSE_DEST_SIZE,
    HV_SPARSE_DEST_WRITE, HV_SPARSE_DEST_SYNC, HV_SPARSE_MEMORY
} HvSparseErrorKind;
typedef struct {
    HvSparseErrorKind kind;
    int system_errno;
    uint64_t position;
} HvSparseError;
int hv_sparse_unpack_ex(const char *src, const char *dst,
                        void (*progress)(uint64_t, uint64_t, void *), void *opaque,
                        HvSparseError *error);

#endif
