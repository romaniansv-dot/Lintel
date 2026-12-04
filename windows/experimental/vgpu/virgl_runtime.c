/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "virgl_runtime.h"
#include <directx-native/dxn_version.h>
#include <virglrenderer.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
struct LintelVirglRuntime {
    LintelVGpu *gpu;
    LintelDeviceControl *device;
    LintelFenceMailbox *mailbox;
    struct virgl_renderer_callbacks callbacks;
    void *backend;
    int renderer_ready,bound;
};
/* virglrenderer is process-global. This guard covers only runtimes created by
 * this adapter: the host must also exclude any other virglrenderer users. */
static pthread_mutex_t owner_mutex=PTHREAD_MUTEX_INITIALIZER;
static int owner_busy;
static void release_owner(void) {pthread_mutex_lock(&owner_mutex);owner_busy=0;pthread_mutex_unlock(&owner_mutex);}
static void unused_fence(void *cookie,uint32_t fence) {(void)cookie;(void)fence;}
/* The pinned same-process Neptune renderer now owns its actual ring-worker
 * suspend and DXMT immediate-context GPU-drain implementation. */
static int renderer_suspend(void *opaque,uint32_t ctx) {
    (void)opaque;return virgl_renderer_context_suspend(ctx);
}
static int renderer_drain(void *opaque,uint32_t ctx) {
    (void)opaque;return virgl_renderer_context_drain(ctx);
}
static int renderer_resume(void *opaque,uint32_t ctx) {
    (void)opaque;return virgl_renderer_context_resume(ctx);
}
static int backend_open(LintelVirglRuntime *r) {
    const char *kind=getenv("NPT_BACKEND"),*d3d=getenv("NPT_D3D11_LIBRARY_PATH"),
        *dxgi=getenv("NPT_DXGI_LIBRARY_PATH"),*d3d12=getenv("NPT_D3D12_LIBRARY_PATH");
    /* The pinned DXMT build is D3D11-only. Prevent an unrelated D3D12 module
     * or manual capset override from silently advertising unsupported paths. */
    if(!kind || strcmp(kind,"dxmt") || !d3d || d3d[0]!='/' || !dxgi || strcmp(d3d,dxgi) ||
       !d3d12 || strcmp(d3d,d3d12) || getenv("NPT_CAPSET_D3D12") || getenv("NPT_CAPSET_CAPS")) return -EINVAL;
    r->backend=dlopen(d3d,RTLD_NOW|RTLD_LOCAL);
    if(!r->backend) return -ENOENT;
    const char *symbols[]={"D3D11CreateDevice","CreateDXGIFactory1","dxmt_event_create",
                           "dxmt_event_close","dxmt_event_dup_fd"};
    for(unsigned i=0;i<sizeof symbols/sizeof symbols[0];i++) if(!dlsym(r->backend,symbols[i])) return -ENOEXEC;
    if(dlsym(r->backend,"D3D12CreateDevice")) return -ENOTSUP;
    union {void *p;uint32_t (*f)(void);} abi={.p=dlsym(r->backend,"dxmt_native_abi_version")};
    if(!abi.p || abi.f()!=DXN_ABI_VERSION) return -EPROTO;
    return 0;
}
static void discard_unbound(LintelVirglRuntime *r) {
    if(r->device) (void)lintel_device_close(&r->device); /* no guest could start */
    if(r->renderer_ready) virgl_renderer_cleanup(r->mailbox);
    if(r->backend) dlclose(r->backend);
    lintel_fence_mailbox_destroy(r->mailbox);
    free(r);release_owner();
}
int lintel_virgl_runtime_open(LintelVirglRuntime **out,LintelVGpu *gpu,
    LintelBlobWindow *window,const NbMemory *memory,LintelGpuAperture *aperture,
    const LintelDeviceHost *host,void (*wake)(void *),void *wake_opaque) {
    if(!out || *out || !gpu || !window || !memory || !aperture || !host || !host->present_blob ||
       window->aperture!=aperture || !lintel_blob_window_matches(window,memory))
        return -EINVAL;
    pthread_mutex_lock(&owner_mutex);
    if(owner_busy) {pthread_mutex_unlock(&owner_mutex);return -EBUSY;}
    owner_busy=1;pthread_mutex_unlock(&owner_mutex);
    LintelVirglRuntime *r=calloc(1,sizeof *r);
    if(!r) {release_owner();return -ENOMEM;}
    r->gpu=gpu;
    int rc=backend_open(r);if(rc) {discard_unbound(r);return rc;}
    r->mailbox=lintel_fence_mailbox_create(wake,wake_opaque);
    if(!r->mailbox) {discard_unbound(r);return -ENOMEM;}
    r->callbacks=(struct virgl_renderer_callbacks){.version=3,.write_fence=unused_fence,
        .write_context_fence=lintel_fence_mailbox_callback};
    /* Poll-based fences; async callbacks are still safe through the mailbox.
     * No EGL/GLX/desktop virgl and no process helper is requested. */
    int flags=VIRGL_RENDERER_NO_VIRGL|VIRGL_RENDERER_NEPTUNE|
              VIRGL_RENDERER_RENDER_SERVER|VIRGL_RENDERER_USE_EXTERNAL_BLOB;
    rc=virgl_renderer_init(r->mailbox,flags,&r->callbacks);
    if(rc) {discard_unbound(r);return rc;}
    r->renderer_ready=1;
    LintelDeviceHost native_host=*host;
    native_host.suspend_context=renderer_suspend;
    native_host.drain_context=renderer_drain;
    native_host.resume_context=renderer_resume;
    rc=lintel_device_open_virgl(&r->device,memory,&native_host);
    if(rc) {discard_unbound(r);return rc;}
    rc=lintel_vgpu_bind_device_for_bringup(gpu,r->device);
    if(rc) {discard_unbound(r);return rc;}
    r->bound=1;
    rc=lintel_vgpu_attach_aperture_for_bringup(gpu,aperture);
    if(!rc) rc=lintel_vgpu_enable_neptune_for_bringup(gpu);
    if(rc) {
        /* Device has not been exposed to a running guest. */
        if(lintel_vgpu_unbind_device(gpu)) {*out=r;return rc;} /* preserve for retry */
        r->bound=0;discard_unbound(r);return rc;
    }
    *out=r;return 0;
}
int lintel_virgl_runtime_pump(LintelVirglRuntime *r) {
    if(!r || !r->bound) return -EINVAL;
    return lintel_fence_mailbox_pump(r->mailbox,r->gpu);
}
int lintel_virgl_runtime_close(LintelVirglRuntime **out) {
    if(!out || !*out) return -EINVAL;
    LintelVirglRuntime *r=*out;
    if(r->bound) {
        int rc=lintel_vgpu_unbind_device(r->gpu);if(rc) return rc;
        r->bound=0;
    }
    if(r->device) {int rc=lintel_device_close(&r->device);if(rc) return rc;}
    /* The pinned thread-mode renderer joins its server/sync threads during
     * cleanup. The mailbox stays alive until after cleanup has returned. */
    if(r->renderer_ready) {virgl_renderer_cleanup(r->mailbox);r->renderer_ready=0;}
    if(r->backend) dlclose(r->backend);
    lintel_fence_mailbox_destroy(r->mailbox);free(r);*out=NULL;release_owner();return 0;
}
