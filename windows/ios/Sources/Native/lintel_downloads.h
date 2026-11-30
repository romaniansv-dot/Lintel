/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_DOWNLOADS_H
#define LINTEL_DOWNLOADS_H
#include <stdint.h>
/* Bounded expansion to a new file only; removes partial output on failure. */
int lintel_expand_bzip2(const char *source, const char *destination, uint64_t limit);
/* Checks the entitlement on the currently installed host, not build settings. */
int lintel_has_debug_entitlement(void);
/* 1 = TXM present, 0 = absent, -1 = could not determine. */
int lintel_txm_status(void);
#endif
