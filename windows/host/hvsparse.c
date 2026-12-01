/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Lintel: bounded, no-clobber HVSPARSE transport; format compatible with WindowsiOS. */
#include "hvsparse.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHUNK (8u << 20)
#define MAX_IMAGE_BYTES (512ull << 30)

static int write_all(int fd, const void *ptr, size_t n) {
    const unsigned char *p = ptr;
    while (n) {
        ssize_t k = write(fd, p, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        p += k; n -= (size_t)k;
    }
    return 0;
}
static int read_all(int fd, void *ptr, size_t n) {
    unsigned char *p = ptr;
    while (n) {
        ssize_t k = read(fd, p, n);
        if (k < 0 && errno == EINTR) continue;
        if (k == 0) { errno = 0; return -1; } /* unexpected EOF */
        if (k < 0) return -1;
        p += k; n -= (size_t)k;
    }
    return 0;
}
static int pwrite_all(int fd, const void *ptr, size_t n, uint64_t offset) {
    const unsigned char *p = ptr;
    while (n) {
        ssize_t k = pwrite(fd, p, n, (off_t)offset);
        if (k < 0 && errno == EINTR) continue;
        if (k == 0) { errno = EIO; return -1; }
        if (k < 0) return -1;
        p += k; n -= (size_t)k; offset += (uint64_t)k;
    }
    return 0;
}
static void encode64(unsigned char b[8], uint64_t v) {
    for (int i = 0; i < 8; i++) b[i] = (unsigned char)(v >> (i * 8));
}
static uint64_t decode64(const unsigned char b[8]) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)b[i] << (i * 8);
    return v;
}
static int record(int fd, uint64_t offset, uint64_t size) {
    unsigned char b[16]; encode64(b, offset); encode64(b + 8, size);
    return write_all(fd, b, sizeof b);
}
static int nonzero(const unsigned char *p, size_t n) {
    for (size_t i = 0; i < n; i++) if (p[i]) return 1;
    return 0;
}
/* A packed record may contain mostly zeroes (the Windows packer records a
   whole 1 MiB chunk whenever any byte is nonzero). Newly truncated output is
   already zero, so never allocate its all-zero blocks. Group adjacent nonzero
   blocks to avoid one pwrite syscall per block. This preserves exact bytes even
   for unaligned legacy records and keeps storage use much lower on sparse FS. */
static int write_sparse_record(int fd, const unsigned char *buf, size_t length, uint64_t offset) {
    const size_t block_size = 4096;
    size_t pos = 0, run_start = 0, run_length = 0;
    while (pos < length) {
        size_t n = block_size - (size_t)((offset + pos) % block_size);
        if (n > length - pos) n = length - pos;
        if (nonzero(buf + pos, n)) {
            if (!run_length) run_start = pos;
            run_length += n;
        } else if (run_length) {
            if (pwrite_all(fd, buf + run_start, run_length, offset + run_start)) return -1;
            run_length = 0;
        }
        pos += n;
    }
    if (run_length && pwrite_all(fd, buf + run_start, run_length, offset + run_start)) return -1;
    return 0;
}

static int open_source(const char *path, struct stat *st) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    if (fstat(fd, st)) { int e = errno; close(fd); errno = e; return -1; }
    if (!S_ISREG(st->st_mode) || st->st_size < 0) {
        close(fd); errno = EINVAL; return -1;
    }
    return fd;
}
int hv_sparse_pack_progress(const char *src, const char *dst,
                           void (*progress)(uint64_t, uint64_t, void *), void *opaque) {
    struct stat st;
    int in = open_source(src, &st), out = -1, rc = -1;
    unsigned char *buf = NULL;
    if (in < 0 || st.st_size <= 0 || (uint64_t)st.st_size > MAX_IMAGE_BYTES) goto done;
    out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (out < 0) goto done;
    buf = malloc(CHUNK);
    if (!buf) goto done;
    uint64_t size = (uint64_t)st.st_size;
    unsigned char encoded[8]; encode64(encoded, size);
    if (write_all(out, "HVSPARSE", 8) || write_all(out, encoded, 8)) goto done;
    uint64_t pos = 0;
    int scan = 0;
    while (pos < size) {
        uint64_t end = size;
#if defined(SEEK_DATA) && defined(SEEK_HOLE)
        if (!scan) {
            errno = 0;
            off_t data = lseek(in, (off_t)pos, SEEK_DATA);
            if (data < 0) {
                if (errno == ENXIO) break;
                if (errno == EINVAL || errno == ENOTSUP) scan = 1;
                else goto done;
            } else {
                pos = (uint64_t)data;
                off_t hole = lseek(in, data, SEEK_HOLE);
                if (hole < 0) {
                    if (errno == EINVAL || errno == ENOTSUP) scan = 1;
                    else goto done;
                } else end = (uint64_t)hole;
            }
        }
#else
        scan = 1;
#endif
        if (end > size || end <= pos) goto done;
        while (pos < end) {
            size_t n = (size_t)((end - pos) > CHUNK ? CHUNK : end - pos);
            // read_all handles short reads; lseek is safe because only this thread owns in.
            if (lseek(in, (off_t)pos, SEEK_SET) < 0 || read_all(in, buf, n)) goto done;
            if (nonzero(buf, n) && (record(out, pos, n) || write_all(out, buf, n))) goto done;
            pos += n;
            if (progress) progress(pos, size, opaque);
        }
    }
    if (record(out, 0, 0) || fsync(out)) goto done;
    if (progress) progress(size, size, opaque);
    rc = 0;
done:
    free(buf);
    if (in >= 0) close(in);
    if (out >= 0) {
        if (close(out)) rc = -1;
        if (rc) unlink(dst);
    }
    return rc;
}
int hv_sparse_pack(const char *src, const char *dst) {
    return hv_sparse_pack_progress(src, dst, NULL, NULL);
}
int hv_sparse_unpack_ex(const char *src, const char *dst,
                        void (*progress)(uint64_t, uint64_t, void *), void *opaque,
                        HvSparseError *error) {
    struct stat st;
    int in = -1, out = -1, rc = -1;
    unsigned char header[16], rec[16], *buf = NULL;
    uint64_t size = 0, last_end = 0;
    HvSparseError detail = {HV_SPARSE_NONE, 0, 0};
#define FAIL(kind_, errno_) do { detail.kind = (kind_); detail.system_errno = (errno_); detail.position = last_end; goto done; } while (0)
#define READ_EXACT(ptr_, n_) do { \
    if (read_all(in, (ptr_), (n_))) { int e = errno; \
        FAIL(e ? HV_SPARSE_SOURCE_READ : HV_SPARSE_BAD_FORMAT, e); } \
} while (0)
    in = open_source(src, &st);
    if (in < 0) FAIL(HV_SPARSE_SOURCE_OPEN, errno);
    READ_EXACT(header, 16);
    if (memcmp(header, "HVSPARSE", 8)) FAIL(HV_SPARSE_BAD_FORMAT, 0);
    size = decode64(header + 8);
    if (!size || size > MAX_IMAGE_BYTES || size > (uint64_t)INT64_MAX) FAIL(HV_SPARSE_BAD_FORMAT, 0);
    out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (out < 0) FAIL(HV_SPARSE_DEST_CREATE, errno);
    if (ftruncate(out, (off_t)size)) FAIL(HV_SPARSE_DEST_SIZE, errno);
    buf = malloc(CHUNK);
    if (!buf) FAIL(HV_SPARSE_MEMORY, ENOMEM);
    for (;;) {
        READ_EXACT(rec, 16);
        uint64_t offset = decode64(rec), length = decode64(rec + 8);
        if (!length) {
            if (offset) FAIL(HV_SPARSE_BAD_FORMAT, 0);
            off_t pos = lseek(in, 0, SEEK_CUR);
            if (pos < 0) FAIL(HV_SPARSE_SOURCE_READ, errno);
            if (pos != st.st_size) FAIL(HV_SPARSE_BAD_FORMAT, 0);
            break;
        }
        if (length > CHUNK || offset < last_end || offset > size || length > size - offset)
            FAIL(HV_SPARSE_BAD_FORMAT, 0);
        READ_EXACT(buf, (size_t)length);
        if (write_sparse_record(out, buf, (size_t)length, offset)) FAIL(HV_SPARSE_DEST_WRITE, errno);
        last_end = offset + length;
        if (progress) progress(last_end, size, opaque);
    }
    if (fsync(out)) FAIL(HV_SPARSE_DEST_SYNC, errno);
    if (progress) progress(size, size, opaque);
    rc = 0;
done:
    free(buf);
    if (in >= 0) close(in);
    if (out >= 0) {
        if (close(out) && rc == 0) {
            detail.kind = HV_SPARSE_DEST_SYNC; detail.system_errno = errno; detail.position = last_end;
            rc = -1;
        }
        if (rc) unlink(dst);
    }
    if (error) *error = detail;
    return rc;
#undef READ_EXACT
#undef FAIL
}
int hv_sparse_unpack(const char *src, const char *dst,
                     void (*progress)(uint64_t, uint64_t, void *), void *opaque) {
    return hv_sparse_unpack_ex(src, dst, progress, opaque, NULL);
}
