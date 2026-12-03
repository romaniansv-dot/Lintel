/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_CPU_IDENTITY_H
#define LINTEL_CPU_IDENTITY_H
#include <stdio.h>
#include <string.h>

/* Map only verified identifiers: a fallback is better than a fabricated chip. */
static inline void lintel_cpu_label(const char *model, char *out, size_t size) {
    if (!size) return;
    if (model && (!strcmp(model, "iPhone18,1") || !strcmp(model, "iPhone18,2")))
        snprintf(out, size, "Apple A19 Pro (Lintel virtual CPU)");
    else if (model && *model)
        snprintf(out, size, "Apple ARM64 host %.100s (Lintel virtual CPU)", model);
    else
        snprintf(out, size, "ARM64 host (Lintel virtual CPU)");
}
#endif
