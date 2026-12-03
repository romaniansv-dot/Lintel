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
#define LINTEL_NEPTUNE_MAX_PENDING 128u
/* These signatures match the corresponding virglrenderer.h public API. */
typedef struct {
    void (*get_cap_set)(uint32_t, uint32_t *, uint32_t *);
    void (*fill_caps)(uint32_t, uint32_t, void *);
    int (*context_create_with_flags)(uint32_t, uint32_t, uint32_t, const char *);
    void (*context_destroy)(uint32_t);
    int (*submit_cmd)(void *, int, int);
    /* Optional for the old accepted-only API; required by submit_fenced. */
    int (*context_create_fence)(uint32_t, uint32_t, uint32_t, uint64_t);
    void (*context_poll)(uint32_t);
} LintelNeptuneApi;
enum {
    LINTEL_NEPTUNE_COMPLETED = 0,
    LINTEL_NEPTUNE_CANCELLED = 1,
    LINTEL_NEPTUNE_FENCE_FAILED = 2
};
enum {
    LINTEL_NEPTUNE_INVALID = -1,
    LINTEL_NEPTUNE_BACKPRESSURE = -2,
    /* Submission was accepted but could not be fenced. Context is poisoned
     * until destroyed; do NOT retry the same command (it could execute twice). */
    LINTEL_NEPTUNE_ACCEPTED_UNFENCED = -3
};
typedef struct {
    uint32_t context_id, ring_index;
    uint64_t request_id, renderer_cookie;
    int status;
} LintelNeptuneCompletion;
typedef struct {
    LintelNeptuneCompletion completion;
    unsigned state; /* 0 free, 1 waiting, 2 terminal/unconsumed */
} LintelNeptunePending;
typedef struct {
    LintelNeptuneApi api;
    uint32_t cap_version, cap_size;
    uint32_t contexts[LINTEL_NEPTUNE_MAX_CONTEXTS];
    uint8_t poisoned[LINTEL_NEPTUNE_MAX_CONTEXTS];
    uint8_t borrowed[LINTEL_NEPTUNE_MAX_CONTEXTS];
    LintelNeptunePending pending[LINTEL_NEPTUNE_MAX_PENDING];
    /* Preserved across close/open. Never recycle a backend cookie, including
     * after a context reset. Zero-initialize the bridge only once. */
    uint64_t next_fence_cookie;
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
/* Borrow an already-created capset-7 context. External owner MUST quiesce
 * CPU/GPU users and release resources before destroying the native context.
 * destroy/close only forget borrowed contexts and cancel pending completions;
 * they NEVER call context_destroy for them. No ownership transfer or singleton. */
int lintel_neptune_context_borrow(LintelNeptune *, uint32_t id);
int lintel_neptune_context_destroy(LintelNeptune *n, uint32_t id);
/* Input is copied into a private aligned buffer; a successful return means
 * accepted by the backend, not GPU completion. Real fences remain required. */
int lintel_neptune_submit(LintelNeptune *n, uint32_t id, const void *data, size_t len);
/* Reserve a bounded completion slot BEFORE submitting, then enqueue a real
 * renderer fence with flags=0 (not mergeable). The caller routes the renderer's
 * write_context_fence callback to signal_fence on the SAME serialized event
 * loop as every bridge operation. Do not call from an arbitrary GPU thread.
 * A zero return is ACCEPTED/PENDING, never proof of GPU completion. */
int lintel_neptune_submit_fenced(LintelNeptune *n, uint32_t context_id,
                                  uint32_t ring_index, uint64_t request_id,
                                  const void *data, size_t length);
/* Return 1 only for an exact pending context/ring/cookie tuple. Stale,
 * duplicate, cross-context, and post-reset notifications are ignored. */
int lintel_neptune_signal_fence(LintelNeptune *n, uint32_t context_id,
                                 uint32_t ring_index, uint64_t renderer_cookie);
/* Returns 1 and consumes one terminal result, or 0. No guest used-ring
 * completion may be published before this returns COMPLETED for that request. */
int lintel_neptune_take_completion(LintelNeptune *n, LintelNeptuneCompletion *out);
void lintel_neptune_poll(LintelNeptune *n);
/* Callback adapter for a renderer initialized with cookie=n. Register it as
 * write_context_fence, or forward an existing host callback to signal_fence. */
void lintel_neptune_virgl_write_context_fence(void *cookie, uint32_t context_id,
                                             uint32_t ring_index, uint64_t fence_cookie);
#endif
