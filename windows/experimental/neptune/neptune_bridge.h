/* SPDX-License-Identifier: GPL-2.0-or-later
 * Experimental host-side Neptune bridge: requires an already initialized,
 * Neptune-enabled virglrenderer. Not connected to Lintel or to a guest.
 * Caller must serialize operations with the renderer and its callbacks.
 */
#ifndef LINTEL_NEPTUNE_BRIDGE_H
#define LINTEL_NEPTUNE_BRIDGE_H
#include <stddef.h>
#include <stdint.h>
#define LINTEL_NEPTUNE_CAPSET 7u
#define LINTEL_NEPTUNE_MAX_CAP_BYTES 65536u
#define LINTEL_NEPTUNE_MAX_COMMAND_BYTES (1024u*1024u)
#define LINTEL_NEPTUNE_MAX_CONTEXTS 32u
/* These signatures match the corresponding virglrenderer.h public API. */
typedef struct {
    void (*get_cap_set)(uint32_t, uint32_t *, uint32_t *);
    void (*fill_caps)(uint32_t, uint32_t, void *);
    int (*context_create_with_flags)(uint32_t, uint32_t, uint32_t, const char *);
    void (*context_destroy)(uint32_t);
    int (*submit_cmd)(void *, int, int);
} LintelNeptuneApi;
typedef struct {
    LintelNeptuneApi api;
    uint32_t cap_version, cap_size;
    uint32_t contexts[LINTEL_NEPTUNE_MAX_CONTEXTS];
    int ready;
} LintelNeptune;
/* Renderer must already have initialized its Neptune backend. On failure the
 * bridge remains unavailable and must not advertise a 3D capability. */
/* Zero-initialize n before its first open, and close before re-opening. */
int lintel_neptune_open(LintelNeptune *n, const LintelNeptuneApi *api);
/* Optional direct binding; virgl_bind.c requires upstream virglrenderer.h. */
int lintel_neptune_open_virglrenderer(LintelNeptune *n);
void lintel_neptune_close(LintelNeptune *n);
int lintel_neptune_caps(LintelNeptune *n, uint32_t version, void *output, size_t len);
int lintel_neptune_context_create(LintelNeptune *n, uint32_t id, const char *name, size_t len);
int lintel_neptune_context_destroy(LintelNeptune *n, uint32_t id);
/* Input is copied into a private aligned buffer; a successful return means
 * accepted by the backend, not GPU completion. Real fences remain required. */
int lintel_neptune_submit(LintelNeptune *n, uint32_t id, const void *data, size_t len);
#endif
