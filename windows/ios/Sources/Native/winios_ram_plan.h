/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINIOS_RAM_PLAN_H
#define WINIOS_RAM_PLAN_H
#include <stdint.h>

/* Mapping a guest the size of all physical RAM leaves no room for the OS.
 * This is a safety headroom, not a guarantee against memory pressure. */
static inline uint64_t winios_ram_first_attempt(uint64_t requested_mb, uint64_t physical_mb) {
    if (physical_mb <= 1024) return 0;
    uint64_t limit = ((physical_mb - 1024) / 256) * 256;
    uint64_t chosen = requested_mb < limit ? requested_mb : limit;
    chosen = (chosen / 256) * 256;
    return chosen >= 2048 ? chosen : 0;
}
/* Explicit maximum choice: try the selected amount, bounded by physical RAM.
 * The OS may still terminate the process under pressure. */
static inline uint64_t winios_ram_max_first_attempt(uint64_t requested_mb, uint64_t physical_mb) {
    uint64_t limit = (physical_mb / 256) * 256;
    uint64_t chosen = requested_mb < limit ? requested_mb : limit;
    chosen = (chosen / 256) * 256;
    return chosen >= 2048 ? chosen : 0;
}
static inline uint64_t winios_ram_for_start(uint64_t requested_mb, uint64_t budget_mb) {
    uint64_t chosen = requested_mb < budget_mb ? requested_mb : budget_mb;
    chosen = (chosen / 256) * 256;
    return chosen >= 2048 ? chosen : 0;
}
#endif
