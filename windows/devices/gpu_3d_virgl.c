/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu_3d_virgl.h"

/* The standard iOS build glob includes every device C file. Leave this adapter
 * inert unless deliberately enabled with a compatible virglrenderer SDK. */
#ifdef LINTEL_ENABLE_EXPERIMENTAL_VIRGL
#include <limits.h>
#include <virglrenderer.h>

static int cap_info(void *opaque, uint32_t index, uint32_t *id, uint32_t *version, uint32_t *size) {
    LintelGpuVirgl *s = opaque;
    if (index != 0) return -1;
    *version = *size = 0;
    virgl_renderer_get_cap_set(s->capset_id, version, size);
    if (!*size || *size > LINTEL_GPU_MAX_CAP_BYTES) return -1;
    *id = s->capset_id;
    return 0;
}
static int cap_read(void *opaque, uint32_t id, uint32_t version, void *output, uint32_t size) {
    uint32_t max_version = 0, max_size = 0;
    LintelGpuVirgl *s = opaque;
    if (id != s->capset_id) return -1;
    virgl_renderer_get_cap_set(id, &max_version, &max_size);
    if (version > max_version || !max_size || size != max_size) return -1;
    virgl_renderer_fill_caps(id, version, output);
    return 0;
}
static int context_create(void *opaque, uint32_t id, uint32_t init, const char *name, uint32_t length) {
    LintelGpuVirgl *s = opaque;
    /* No other context_init flags are supported by this incomplete adapter. */
    if (id > INT_MAX || init != s->capset_id) return -1;
    return virgl_renderer_context_create_with_flags(id, init, length, name);
}
static void context_destroy(void *opaque, uint32_t id) { (void)opaque; virgl_renderer_context_destroy(id); }
static int submit(void *opaque, uint32_t id, const void *buf, uint32_t bytes) {
    (void)opaque;
    if ((bytes & 3u) || bytes / 4u > INT_MAX) return -1;
    return virgl_renderer_submit_cmd((void *)buf, (int)id, (int)(bytes / 4u));
}
int lintel_gpu_virgl_backend(LintelGpuVirgl *state, uint32_t capset_id, LintelGpu3dBackend *out) {
    uint32_t v = 0, size = 0;
    if (!state || !out || !capset_id || capset_id > 255) return -1;
    virgl_renderer_get_cap_set(capset_id, &v, &size);
    if (!size || size > LINTEL_GPU_MAX_CAP_BYTES) return -1;
    state->capset_id = capset_id;
    *out = (LintelGpu3dBackend){ state, cap_info, cap_read, context_create, context_destroy, submit };
    return 0;
}
#else
int lintel_gpu_virgl_backend(LintelGpuVirgl *state, uint32_t capset_id, LintelGpu3dBackend *out) {
    (void)state; (void)capset_id; (void)out;
    return -1;
}
#endif
