#define _DARWIN_C_SOURCE 1
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <directx-native/dxn_shm.h>

#ifndef __APPLE__
unsigned int arc4random(void)
{
    return 0x12345678u;
}
#endif

int dxn_test_shm_open(const char *name, int flags, mode_t mode)
{
    (void)name;
    (void)flags;
    (void)mode;
    errno = EACCES;
    return -1;
}

int main(void)
{
    char directory[] = "/tmp/dxn-sandbox-test-XXXXXX";
    assert(mkdtemp(directory));
    assert(setenv("TMPDIR", directory, 1) == 0);

    int fd = dxn_shm_create(32768);
    assert(fd >= 0);

    struct stat st;
    assert(fstat(fd, &st) == 0 && st.st_size == 32768);
    assert((st.st_mode & 0777) == 0600);
    assert(fcntl(fd, F_GETFD) & FD_CLOEXEC);

    void *mapping = mmap(NULL, 32768, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    assert(mapping != MAP_FAILED);
    memset(mapping, 0x5a, 32768);
    assert(((unsigned char *)mapping)[32767] == 0x5a);

    DIR *dir = opendir(directory);
    assert(dir);
    int entries = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            entries++;
    }
    closedir(dir);
    assert(entries == 0);

    munmap(mapping, 32768);
    close(fd);
    assert(rmdir(directory) == 0);
    assert(unsetenv("TMPDIR") == 0);
    errno = 0;
    assert(dxn_shm_create(4096) == -1 && errno == ENOENT);
    puts("PASS: sandbox-denied POSIX shm uses secure unlinked TMPDIR backing");
    return 0;
}
