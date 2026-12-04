/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu_3d_protocol.h"
#include <stdlib.h>
#include <string.h>

/* Wire values from the virtio GPU specification. */
enum { GET_CAPSET_INFO = 0x108, GET_CAPSET = 0x109,
       CTX_CREATE = 0x200, CTX_DESTROY = 0x201, SUBMIT_3D = 0x207,
       OK_NODATA = 0x1100, OK_CAPSET_INFO = 0x1102, OK_CAPSET = 0x1103,
       ERR_UNSPEC = 0x1200, ERR_OUT_OF_MEMORY = 0x1201,
       ERR_INVALID_CONTEXT = 0x1204, ERR_INVALID_PARAMETER = 0x1205 };
#define HDR 24u

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr32(uint8_t *p, uint32_t n) {
    p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); p[2] = (uint8_t)(n >> 16); p[3] = (uint8_t)(n >> 24);
}
static size_t reply(uint8_t *p, uint32_t type) {
    memset(p, 0, HDR); wr32(p, type); return HDR;
}
static int find_context(const LintelGpu3dProtocol *g, uint32_t id) {
    if (!id) return -1;
    for (unsigned i = 0; i < LINTEL_GPU_MAX_CONTEXTS; ++i)
        if (g->contexts[i] == id) return (int)i;
    return -1;
}
int lintel_gpu_3d_init(LintelGpu3dProtocol *g, const LintelGpu3dBackend *b) {
    if (!g || !b || !b->cap_info || !b->cap_read || !b->context_create || !b->context_destroy || !b->submit) return -1;
    memset(g, 0, sizeof *g); g->backend = *b; return 0;
}
void lintel_gpu_3d_reset(LintelGpu3dProtocol *g) {
    if (!g || !g->backend.context_destroy) return;
    for (unsigned i = 0; i < LINTEL_GPU_MAX_CONTEXTS; ++i) {
        if (g->contexts[i]) g->backend.context_destroy(g->backend.opaque, g->contexts[i]);
        g->contexts[i] = 0;
    }
}
size_t lintel_gpu_3d_command(LintelGpu3dProtocol *g, const void *request, size_t n, void *response, size_t capacity) {
    if (!g || !request || !response || n < HDR || capacity < HDR || n > LINTEL_GPU_MAX_COMMAND_BYTES + 96u ||
        !g->backend.cap_info || !g->backend.cap_read || !g->backend.context_create || !g->backend.context_destroy || !g->backend.submit) return 0;
    uint8_t *req = malloc(n), *out = response;
    if (!req) return reply(out, ERR_OUT_OF_MEMORY);
    memcpy(req, request, n);
    uint32_t type = rd32(req), flags = rd32(req + 4), ctx = rd32(req + 16);
    size_t result = HDR;
    /* Fenced operations need asynchronous completion tied to the GPU, which is
       not implemented here. Never acknowledge them as already complete. */
    if (flags || req[20] || req[21] || req[22] || req[23]) { reply(out, ERR_INVALID_PARAMETER); goto done; }
    switch (type) {
    case GET_CAPSET_INFO: {
        uint32_t id = 0, version = 0, bytes = 0;
        if (n < 32 || capacity < 40 || g->backend.cap_info(g->backend.opaque, rd32(req + 24), &id, &version, &bytes) ||
            !id || !bytes || bytes > LINTEL_GPU_MAX_CAP_BYTES) { reply(out, ERR_INVALID_PARAMETER); break; }
        reply(out, OK_CAPSET_INFO); wr32(out + 24, id); wr32(out + 28, version); wr32(out + 32, bytes); wr32(out + 36, 0); result = 40;
        break;
    }
    case GET_CAPSET: {
        uint32_t id, ver, size, wanted, wanted_ver;
        if (n < 32) { reply(out, ERR_INVALID_PARAMETER); break; }
        wanted = rd32(req + 24); wanted_ver = rd32(req + 28);
        unsigned i;
        for (i = 0; i < 64; ++i) {
            id = ver = size = 0;
            if (g->backend.cap_info(g->backend.opaque, i, &id, &ver, &size)) break;
            if (id == wanted) break;
        }
        if (i == 64 || id != wanted || !id || wanted_ver > ver || !size || size > LINTEL_GPU_MAX_CAP_BYTES || capacity - HDR < size) {
            reply(out, ERR_INVALID_PARAMETER); break;
        }
        /* Backend output never goes into guest-visible memory until success. */
        uint8_t *caps = calloc(1, size);
        if (!caps) { reply(out, ERR_OUT_OF_MEMORY); break; }
        if (g->backend.cap_read(g->backend.opaque, id, wanted_ver, caps, size)) reply(out, ERR_UNSPEC);
        else { reply(out, OK_CAPSET); memcpy(out + HDR, caps, size); result += size; }
        free(caps); break;
    }
    case CTX_CREATE: {
        if (n < 96 || !ctx || rd32(req + 24) > 64 || find_context(g, ctx) >= 0) { reply(out, ERR_INVALID_PARAMETER); break; }
        unsigned i; for (i = 0; i < LINTEL_GPU_MAX_CONTEXTS && g->contexts[i]; ++i) {}
        if (i == LINTEL_GPU_MAX_CONTEXTS) { reply(out, ERR_OUT_OF_MEMORY); break; }
        if (g->backend.context_create(g->backend.opaque, ctx, rd32(req + 28), (const char *)(req + 32), rd32(req + 24))) { reply(out, ERR_UNSPEC); break; }
        g->contexts[i] = ctx; reply(out, OK_NODATA); break;
    }
    case CTX_DESTROY: {
        int i = find_context(g, ctx);
        if (i < 0) { reply(out, ERR_INVALID_CONTEXT); break; }
        g->backend.context_destroy(g->backend.opaque, ctx); g->contexts[i] = 0; reply(out, OK_NODATA); break;
    }
    case SUBMIT_3D: {
        if (n < 32) { reply(out, ERR_INVALID_PARAMETER); break; }
        uint32_t bytes = rd32(req + 24);
        if (find_context(g, ctx) < 0) { reply(out, ERR_INVALID_CONTEXT); break; }
        if (!bytes || bytes > LINTEL_GPU_MAX_COMMAND_BYTES || (bytes & 3) || (size_t)bytes > n - 32) { reply(out, ERR_INVALID_PARAMETER); break; }
        if (g->backend.submit(g->backend.opaque, ctx, req + 32, bytes)) reply(out, ERR_UNSPEC);
        else reply(out, OK_NODATA);
        break;
    }
    default: reply(out, ERR_UNSPEC); break;
    }
done:
    free(req); return result;
}
