/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "winios_ram_plan.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
int main(void) {
    assert(winios_ram_first_attempt(8192, 12288) == 8192);
    assert(winios_ram_first_attempt(4096, 6144) == 4096);
    assert(winios_ram_first_attempt(8192, 6144) == 5120);
    assert(winios_ram_first_attempt(UINT64_MAX, 6144) == 5120);
    assert(winios_ram_first_attempt(8192, 0) == 0);
    assert(winios_ram_first_attempt(1024, 6144) == 0);
    assert(winios_ram_max_first_attempt(8192, 6144) == 6144);
    assert(winios_ram_max_first_attempt(4096, 6144) == 4096);
    assert(winios_ram_max_first_attempt(UINT64_MAX, 6144) == 6144);
    assert(winios_ram_max_first_attempt(8192, 0) == 0);
    assert(winios_ram_max_first_attempt(1024, 6144) == 0);
    assert(winios_ram_for_start(8192, 4352) == 4352);
    assert(winios_ram_for_start(3072, 8192) == 3072);
    assert(winios_ram_for_start(4096, 1024) == 0);
    puts("PASS: selected RAM, physical headroom and fallback");
}
