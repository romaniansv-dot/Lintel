/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_VIRGL_RUNTIME_H
#define LINTEL_VIRGL_RUNTIME_H
#include "fence_mailbox.h"
#include "blob_window.h"
typedef struct LintelVirglRuntime LintelVirglRuntime;
/* Experimental only. Caller must own the process-global renderer exclusively,
 * before ANY virglrenderer/capset use set NPT_BACKEND=dxmt and all three
 * NPT_D3D11_LIBRARY_PATH, NPT_DXGI_LIBRARY_PATH, NPT_D3D12_LIBRARY_PATH to
 * the SAME absolute, bundled D3D11-only DXMT image. The app installer must
 * sign the complete bundle and embedded image. Capset overrides are not
 * accepted; never mutate these environment variables while it is alive.
 * `memory` must come from `window`, whose aperture must be `aperture`. The
 * linked virglrenderer must use in-process server and worker threads. This
 * runtime installs the patched renderer's real context suspend/GPU-drain/
 * resume callbacks; `host->present_blob` and its opaque output target, renderer,
 * window, pin callbacks, GPU and wake target must outlive this runtime. The
 * iOS VM startup advertises guest 3D only after this open and associated device
 * and aperture bindings succeed.
 * `wake` may run on any native thread and must only wake the VM owner loop.
 * On a lifecycle-invariant failure after binding, open may return an error with
 * *out non-NULL: retain it and retry close after stopping all guest activity. */
int lintel_virgl_runtime_open(LintelVirglRuntime **,LintelVGpu *,
    LintelBlobWindow *,const NbMemory *,LintelGpuAperture *,const LintelDeviceHost *,
    void (*wake)(void *),void *wake_opaque);
/* Owner-loop only; pump frequently and on wake. Not proof of GPU completion. */
int lintel_virgl_runtime_pump(LintelVirglRuntime *);
/* Owner-loop only, after all guest PCI and poll accesses have stopped and the
 * guest reset succeeded. If cleanup fails, retain EVERY object and retry. The
 * backend's real CPU/GPU quiesce contract must have been satisfied by reset. */
int lintel_virgl_runtime_close(LintelVirglRuntime **);
#endif
