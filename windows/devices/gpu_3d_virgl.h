/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_GPU_3D_VIRGL_H
#define LINTEL_GPU_3D_VIRGL_H
#include "gpu_3d_protocol.h"

/* EXPERIMENTAL. Caller must initialize a compatible virglrenderer first, keep
 * it alive for the adapter's lifetime, and serialize calls. The capset id must
 * be obtained from the exact renderer/driver version in use; no hardcoded ABI.
 * This does NOT implement resources, virtqueues, scanout or GPU fence handling. */
typedef struct LintelGpuVirgl { uint32_t capset_id; } LintelGpuVirgl;
int lintel_gpu_virgl_backend(LintelGpuVirgl *state, uint32_t capset_id, LintelGpu3dBackend *out);
#endif
