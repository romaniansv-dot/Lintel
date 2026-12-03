/* SPDX-License-Identifier: GPL-2.0-or-later
 * Optional direct public API adapter. Requires an initialized Neptune renderer.
 * Not linked into production and does not enable any device feature. */
#include "blob_resources.h"
#include <virglrenderer.h>
static int create_blob(const NbCreateArgs *a) {
    const struct virgl_renderer_resource_create_blob_args v={
        .res_handle=a->res_handle,.ctx_id=a->ctx_id,.blob_mem=a->blob_mem,
        .blob_flags=a->blob_flags,.blob_id=a->blob_id,.size=a->size,
        .iovecs=a->iovecs,.num_iovs=a->num_iovs
    };
    return virgl_renderer_resource_create_blob(&v);
}
int nb_open_virgl(NbStore **out,const NbMemory *memory) {
    const NbApi api={
        .create=create_blob,.unref=virgl_renderer_resource_unref,
        .attach=virgl_renderer_ctx_attach_resource,
        .detach=virgl_renderer_ctx_detach_resource,
        .map=virgl_renderer_resource_map,.unmap=virgl_renderer_resource_unmap,
        .map_info=virgl_renderer_resource_get_map_info,
        .context_create=virgl_renderer_context_create_with_flags,
        .context_destroy=virgl_renderer_context_destroy
    };
    return nb_open(out,&api,memory);
}
