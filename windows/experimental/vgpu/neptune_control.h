/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_NEPTUNE_CONTROL_H
#define LINTEL_NEPTUNE_CONTROL_H
#include "../neptune/neptune_bridge.h"
#define LINTEL_NPT_DEFERRED ((size_t)-1)
typedef struct {
    uint64_t ticket,backend_request;
    uint8_t header[24];
    int active;
} LintelNptRequest;
typedef struct {
    /* Exclusive ownership of the bridge's contexts and completion stream.
     * Every entry point and renderer callback runs on one serialized loop. */
    LintelNeptune *renderer;
    uint64_t next_request;
    LintelNptRequest requests[LINTEL_NEPTUNE_MAX_PENDING];
} LintelNptControl;
void lintel_npt_control_init(LintelNptControl *,LintelNeptune *);
/* Does not advertise a device or 3D features. Accepts an OWNED request snapshot,
 * never a live guest pointer. cap>=24 required; zero means insufficient buffer;
 * DEFERRED means retain the virtqueue request until take_response returns its
 * ticket. Other returns are immediate response length. */
size_t lintel_npt_control_execute(LintelNptControl *,uint64_t ticket,
                                  const uint8_t *,size_t,uint8_t *,size_t);
/* Poll backend progress, and dequeue one completed/failed renderer timeline.
 * Caller copies the returned header into the retained descriptor and only THEN
 * publishes its used-ring entry. Never interpret a CPU ring as GPU proof. */
int lintel_npt_control_take_response(LintelNptControl *,uint64_t *,uint8_t response[24]);
/* Destroy controlled contexts and discard stale pending replies. The transport
 * owner must separately reset its queues; never publish old used entries. */
void lintel_npt_control_reset(LintelNptControl *);
#endif
