/* SPDX-License-Identifier: GPL-2.0-or-later
 * Bind one unified controller to an already initialized virglrenderer. This
 * does not initialize the renderer or provide CPU/GPU quiescence. */
#include "device_control.h"
#include <virglrenderer.h>
static int create_blob(const NbCreateArgs *a) {
    const struct virgl_renderer_resource_create_blob_args args={
        .res_handle=a->res_handle,.ctx_id=a->ctx_id,.blob_mem=a->blob_mem,
        .blob_flags=a->blob_flags,.blob_id=a->blob_id,.size=a->size,
        .iovecs=a->iovecs,.num_iovs=a->num_iovs
    };
    return virgl_renderer_resource_create_blob(&args);
}
int lintel_device_open_virgl(LintelDeviceControl **out,const NbMemory *memory,
                             const LintelDeviceHost *host) {
    const LintelNeptuneApi bridge={
        .get_cap_set=virgl_renderer_get_cap_set,.fill_caps=virgl_renderer_fill_caps,
        .context_create_with_flags=virgl_renderer_context_create_with_flags,
        .context_destroy=virgl_renderer_context_destroy,.submit_cmd=virgl_renderer_submit_cmd,
        .context_create_fence=virgl_renderer_context_create_fence,.context_poll=virgl_renderer_context_poll
    };
    const NbApi resources={
        .create=create_blob,.unref=virgl_renderer_resource_unref,
        .attach=virgl_renderer_ctx_attach_resource,.detach=virgl_renderer_ctx_detach_resource,
        .map=virgl_renderer_resource_map,.unmap=virgl_renderer_resource_unmap,
        .map_info=virgl_renderer_resource_get_map_info,
        .context_create=virgl_renderer_context_create_with_flags,.context_destroy=virgl_renderer_context_destroy
    };
    return lintel_device_open(out,&bridge,&resources,memory,host);
}
