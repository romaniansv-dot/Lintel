/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "machine.h"
#include "disk.h"
int hv_knob[HV_K_COUNT];
static int sync_calls;
static int sync_result;
int __wrap_fsync(int fd) { assert(fd == 9); ++sync_calls; return sync_result; }
int main(void) {
    HvDisk d = {.fd = 9, .readonly = 0};
    assert(hv_disk_flush(&d) == 0 && sync_calls == 1);
    sync_result = -1;
    assert(hv_disk_flush(&d) == -1 && sync_calls == 2);
    d.readonly = 1;
    assert(hv_disk_flush(&d) == 0 && sync_calls == 2);
    d.readonly = 0; hv_knob[HV_K_FLUSH] = 1;
    assert(hv_disk_flush(&d) == 0 && sync_calls == 2);
    puts("Disk flush: default sync, error propagation and readonly behavior passed");
}
