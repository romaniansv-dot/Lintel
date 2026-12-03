/* SPDX-License-Identifier: GPL-2.0-or-later
 * This binding is only for an explicitly initialized Neptune virglrenderer.
 * It is not linked into Lintel's production build. */
#include "neptune_bridge.h"
#include <virglrenderer.h>
int lintel_neptune_open_virglrenderer(LintelNeptune *n) {
    const LintelNeptuneApi api={
        .get_cap_set=virgl_renderer_get_cap_set,
        .fill_caps=virgl_renderer_fill_caps,
        .context_create_with_flags=virgl_renderer_context_create_with_flags,
        .context_destroy=virgl_renderer_context_destroy,
        .submit_cmd=virgl_renderer_submit_cmd,
        .context_create_fence=virgl_renderer_context_create_fence,
        .context_poll=virgl_renderer_context_poll,
    };
    return lintel_neptune_open(n,&api);
}
