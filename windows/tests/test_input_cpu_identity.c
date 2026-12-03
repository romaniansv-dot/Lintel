/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "cpu_identity.h"
#include "fb_input_refresh.h"

int main(void) {
    char s[192];
    lintel_cpu_label("iPhone18,1", s, sizeof(s));
    assert(strcmp(s, "Apple A19 Pro (Lintel virtual CPU)") == 0);
    lintel_cpu_label("iPhone18,2", s, sizeof(s));
    assert(strstr(s, "A19 Pro") != NULL);
    lintel_cpu_label("iPad99,9", s, sizeof(s));
    assert(strstr(s, "iPad99,9") && !strstr(s, "A19"));
    lintel_cpu_label("", s, sizeof(s));
    assert(strcmp(s, "ARM64 host (Lintel virtual CPU)") == 0);
    lintel_cpu_label("iPhone18,1", s, 5);
    assert(s[4] == '\0');
    _Atomic unsigned n = 0;
    hv_fb_input_refresh_consume(&n); assert(atomic_load(&n) == 0);
    hv_fb_input_refresh_note(&n); assert(atomic_load(&n) == 8);
    hv_fb_input_refresh_consume(&n); assert(atomic_load(&n) == 7);
    hv_fb_input_refresh_note(&n); assert(atomic_load(&n) == 8);
    for (int i = 0; i < 10; i++) hv_fb_input_refresh_consume(&n);
    assert(atomic_load(&n) == 0);
    puts("Input refresh and CPU identity tests passed");
}
