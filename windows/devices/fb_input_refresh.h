/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_FB_INPUT_REFRESH_H
#define LINTEL_FB_INPUT_REFRESH_H
#include <stdatomic.h>
/* Briefly present every available frame after input, then return to idle change detection. */
#define LINTEL_INPUT_REFRESH_FRAMES 8u
static inline void hv_fb_input_refresh_note(_Atomic unsigned *n) {
    atomic_store_explicit(n, LINTEL_INPUT_REFRESH_FRAMES, memory_order_relaxed);
}
static inline void hv_fb_input_refresh_consume(_Atomic unsigned *n) {
    unsigned before = atomic_load_explicit(n, memory_order_relaxed);
    while (before && !atomic_compare_exchange_weak_explicit(n, &before, before - 1,
                        memory_order_relaxed, memory_order_relaxed)) {}
}
#endif
