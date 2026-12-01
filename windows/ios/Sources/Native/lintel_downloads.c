/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "lintel_downloads.h"
#include <bzlib.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
extern void *SecTaskCreateFromSelf(CFAllocatorRef);
extern CFTypeRef SecTaskCopyValueForEntitlement(void *, CFStringRef, CFErrorRef *);
#endif

int lintel_has_debug_entitlement(void) {
#ifdef __APPLE__
    void *task = SecTaskCreateFromSelf(NULL);
    if (!task) return 0;
    CFTypeRef value = SecTaskCopyValueForEntitlement(task, CFSTR("get-task-allow"), NULL);
    int allowed = value == kCFBooleanTrue;
    if (value) CFRelease(value);
    CFRelease(task);
    return allowed;
#else
    return 0;
#endif
}

int lintel_expand_bzip2(const char *source, const char *destination, uint64_t limit) {
    int input = open(source, O_RDONLY | O_NOFOLLOW);
    if (input < 0) return -1;
    struct stat st;
    if (fstat(input, &st) != 0 || !S_ISREG(st.st_mode)) { close(input); return -1; }
    FILE *src = fdopen(input, "rb");
    if (!src) { close(input); return -1; }
    int output = open(destination, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (output < 0) { fclose(src); return -1; }
    int error = BZ_OK, result = -1;
    BZFILE *bz = BZ2_bzReadOpen(&error, src, 0, 0, NULL, 0);
    uint64_t total = 0;
    if (bz && error == BZ_OK) {
        char buffer[65536];
        while (error == BZ_OK) {
            int count = BZ2_bzRead(&error, bz, buffer, sizeof buffer);
            if ((error != BZ_OK && error != BZ_STREAM_END) || count < 0 || (uint64_t)count > limit - total) goto done;
            total += (uint64_t)count;
            int pos = 0;
            while (pos < count) {
                ssize_t n = write(output, buffer + pos, (size_t)(count - pos));
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) goto done;
                pos += (int)n;
            }
        }
        void *unused = NULL;
        int unused_count = 0, tail_error = BZ_OK;
        BZ2_bzReadGetUnused(&tail_error, bz, &unused, &unused_count);
        if (error == BZ_STREAM_END && total >= 1048576 && tail_error == BZ_OK && unused_count == 0 && fgetc(src) == EOF && !ferror(src) && fsync(output) == 0) result = 0;
    }
done:
    if (bz) BZ2_bzReadClose(&error, bz);
    if (close(output) != 0) result = -1;
    fclose(src);
    if (result != 0) unlink(destination);
    return result;
}

/* Device-tree capability query through runtime symbols: no IOKit header is
 * imported into Swift and unknown is never treated as absent. Sideload-only SPI. */
int lintel_txm_status(void) {
#ifdef __APPLE__
    static int cached = -2;
    if (cached != -2) return cached;
    cached = -1;
    void *library = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_LAZY | RTLD_LOCAL);
    if (!library) return cached;
    uint32_t (*entry)(uint32_t, const char *) = dlsym(library, "IORegistryEntryFromPath");
    CFTypeRef (*property)(uint32_t, CFStringRef, CFAllocatorRef, uint32_t) = dlsym(library, "IORegistryEntryCreateCFProperty");
    int (*release_object)(uint32_t) = dlsym(library, "IOObjectRelease");
    if (entry && property && release_object) {
        uint32_t node = entry(0, "IODeviceTree:/chosen/memory-map");
        if (node) {
            CFTypeRef keys = property(node, CFSTR("IORegistryEntryPropertyKeys"), kCFAllocatorDefault, 0);
            release_object(node);
            if (keys && CFGetTypeID(keys) == CFArrayGetTypeID()) {
                CFArrayRef names = (CFArrayRef)keys;
                cached = CFArrayContainsValue(names, CFRangeMake(0, CFArrayGetCount(names)), CFSTR("TXM")) ? 1 : 0;
            }
            if (keys) CFRelease(keys);
        }
    }
    dlclose(library);
    return cached;
#else
    return -1;
#endif
}
