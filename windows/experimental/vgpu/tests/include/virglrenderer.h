/* Test-only ABI shim. iPhone compile uses the pinned upstream public header. */
#ifndef LINTEL_TEST_VIRGLRENDERER_H
#define LINTEL_TEST_VIRGLRENDERER_H
#include <stdint.h>
#include <sys/uio.h>
#define VIRGL_RENDERER_USE_EXTERNAL_BLOB (1 << 5)
#define VIRGL_RENDERER_NO_VIRGL (1 << 7)
#define VIRGL_RENDERER_RENDER_SERVER (1 << 9)
#define VIRGL_RENDERER_NEPTUNE (1 << 15)
struct virgl_renderer_gl_ctx_param;
typedef void *virgl_renderer_gl_context;
struct virgl_renderer_callbacks {
    int version;
    void (*write_fence)(void *,uint32_t);
    virgl_renderer_gl_context (*create_gl_context)(void *,int,struct virgl_renderer_gl_ctx_param *);
    void (*destroy_gl_context)(void *,virgl_renderer_gl_context);
    int (*make_current)(void *,int,virgl_renderer_gl_context);
    int (*get_drm_fd)(void *);
    void (*write_context_fence)(void *,uint32_t,uint32_t,uint64_t);
    int (*get_server_fd)(void *,uint32_t);
    void *(*get_egl_display)(void *);
};
int virgl_renderer_init(void *,int,struct virgl_renderer_callbacks *);
void virgl_renderer_cleanup(void *);
struct virgl_renderer_resource_create_blob_args {
    uint32_t res_handle,ctx_id,blob_mem,blob_flags;
    uint64_t blob_id,size;
    const struct iovec *iovecs;
    uint32_t num_iovs;
};
void virgl_renderer_get_cap_set(uint32_t,uint32_t *,uint32_t *);
void virgl_renderer_fill_caps(uint32_t,uint32_t,void *);
int virgl_renderer_context_create_with_flags(uint32_t,uint32_t,uint32_t,const char *);
void virgl_renderer_context_destroy(uint32_t);
int virgl_renderer_submit_cmd(void *,int,int);
int virgl_renderer_context_create_fence(uint32_t,uint32_t,uint32_t,uint64_t);
void virgl_renderer_context_poll(uint32_t);
int virgl_renderer_context_suspend(uint32_t);
int virgl_renderer_context_drain(uint32_t);
int virgl_renderer_context_resume(uint32_t);
int virgl_renderer_resource_create_blob(const struct virgl_renderer_resource_create_blob_args *);
void virgl_renderer_resource_unref(uint32_t);
void virgl_renderer_ctx_attach_resource(int,int);
void virgl_renderer_ctx_detach_resource(int,int);
int virgl_renderer_resource_map(uint32_t,void **,uint64_t *);
int virgl_renderer_resource_unmap(uint32_t);
int virgl_renderer_resource_get_map_info(uint32_t,uint32_t *);
#endif
