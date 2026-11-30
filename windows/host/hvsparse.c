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
        if (k <= 0) return -1;
        p += k; n -= (size_t)k;
    }
    return 0;
}
static int pwrite_all(int fd, const void *ptr, size_t n, uint64_t offset) {
    const unsigned char *p = ptr;
    while (n) {
        ssize_t k = pwrite(fd, p, n, (off_t)offset);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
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
static int open_source(const char *path, struct stat *st) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    if (fstat(fd, st) || !S_ISREG(st->st_mode) || st->st_size < 0) {
        close(fd); return -1;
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
int hv_sparse_unpack(const char *src, const char *dst,
                     void (*progress)(uint64_t, uint64_t, void *), void *opaque) {
    struct stat st;
    int in = open_source(src, &st), out = -1, rc = -1;
    unsigned char header[16], rec[16], *buf = NULL;
    if (in < 0 || read_all(in, header, 16) || memcmp(header, "HVSPARSE", 8)) goto done;
    uint64_t size = decode64(header + 8), last_end = 0;
    if (!size || size > MAX_IMAGE_BYTES || size > (uint64_t)INT64_MAX) goto done;
    out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (out < 0 || ftruncate(out, (off_t)size)) goto done;
    buf = malloc(CHUNK);
    if (!buf) goto done;
    for (;;) {
        if (read_all(in, rec, 16)) goto done;
        uint64_t offset = decode64(rec), length = decode64(rec + 8);
        if (!length) {
            if (offset || lseek(in, 0, SEEK_CUR) != st.st_size) goto done;
            break;
        }
        // Subtraction avoids offset+length wraparound. Ordered disjoint records bound work.
        if (length > CHUNK || offset < last_end || offset > size || length > size - offset) goto done;
        if (read_all(in, buf, (size_t)length) || pwrite_all(out, buf, (size_t)length, offset)) goto done;
        last_end = offset + length;
        if (progress) progress(last_end, size, opaque);
    }
    if (fsync(out)) goto done;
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
