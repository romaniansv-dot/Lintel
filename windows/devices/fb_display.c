#include "fb_display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* RAMFBCfg written by EDK2 QemuRamFbDxe via fw_cfg DMA to "etc/ramfb" (28 bytes, big-endian):
   struct RAMFBCfg {
       uint64_t addr;
       uint32_t fourcc;
       uint32_t flags;
       uint32_t width;
       uint32_t height;
       uint32_t stride;
   } __attribute__((packed));
*/

static uint32_t be32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return __builtin_bswap32(v);
}

static uint64_t be64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, 8);
    return __builtin_bswap64(v);
}

static void on_ramfb_write(void *opaque, const uint8_t *data, uint32_t len) {
    HvFbDisplay *fb = opaque;
    if (len < 28) return;

    uint64_t addr = be64(data + 0);
    uint32_t fourcc = be32(data + 8);
    uint32_t width = be32(data + 16);
    uint32_t height = be32(data + 20);
    uint32_t stride = be32(data + 24);

    if (width < 64 || width > 8192 || height < 64 || height > 8192) return;
    if (stride == 0) stride = width * 4;
    if (stride < width * 4 || stride > 65536) return;

    uint64_t total_bytes = (uint64_t)stride * (height - 1) + (uint64_t)width * 4;
    void *host_ptr = hv_phys_ptr(fb->m, addr, total_bytes);
    if (!host_ptr) {
        fprintf(stderr, "winvm: ramfb ignored invalid PA 0x%llx (%ux%u stride %u)\n",
                (unsigned long long)addr, width, height, stride);
        return;
    }

    pthread_mutex_lock(&fb->mu);
    fb->fb_pa = addr;
    fb->fb_host = (const uint8_t *)host_ptr;
    fb->width = width;
    fb->height = height;
    fb->stride = stride;
    fb->fourcc = fourcc;
    fb->active = 1;
    pthread_mutex_unlock(&fb->mu);

    fprintf(stderr, "winvm: ramfb configured %ux%u stride=%u fourcc=0x%08x at PA 0x%llx\n",
            width, height, stride, fourcc, (unsigned long long)addr);
}

HvFbDisplay *hv_fb_display_create(HvMachine *m, HvFwCfg *fw_cfg) {
    HvFbDisplay *fb = calloc(1, sizeof *fb);
    fb->m = m;
    pthread_mutex_init(&fb->mu, NULL);
    if (fw_cfg) {
        hv_fw_cfg_add_writable_file(fw_cfg, "etc/ramfb", 28, on_ramfb_write, fb);
    }
    return fb;
}

int hv_fb_display_get_frame(HvFbDisplay *fb, const uint8_t **pixels, uint32_t *w, uint32_t *h, uint32_t *stride) {
    if (hv_fb_display_lock_frame(fb,pixels,w,h,stride)!=0) return -1;
    hv_fb_display_unlock_frame(fb);
    return 0;
}

int hv_fb_display_lock_frame(HvFbDisplay *fb,const uint8_t **pixels,
                             uint32_t *w,uint32_t *h,uint32_t *stride) {
    if (!fb || !pixels || !w || !h || !stride) return -1;
    pthread_mutex_lock(&fb->mu);
    if(fb->gpu_active && fb->gpu_host && fb->gpu_width && fb->gpu_height) {
        *pixels=fb->gpu_host;*w=fb->gpu_width;*h=fb->gpu_height;*stride=fb->gpu_stride;
        return 0;
    }
    if (!fb->active || !fb->fb_host || !fb->width || !fb->height) {
        pthread_mutex_unlock(&fb->mu);
        return -1;
    }
    *pixels = fb->fb_host;
    *w = fb->width;
    *h = fb->height;
    *stride = fb->stride;
    return 0;
}

void hv_fb_display_unlock_frame(HvFbDisplay *fb) {
    if(!fb) return;
    pthread_mutex_unlock(&fb->mu);
}

int hv_fb_display_publish_gpu(HvFbDisplay *fb,const uint8_t *pixels,uint64_t bytes,
                              uint32_t width,uint32_t height,uint32_t stride,
                              uint32_t offset,uint32_t format) {
    if(!fb) return -EINVAL;
    if(!pixels) {
        if(bytes) return -EINVAL;
        hv_fb_display_clear_gpu(fb);
        return 0;
    }
    if(width<16 || height<16 || width>8192 || height>8192 ||
       (format!=1 && format!=2) || stride<(uint64_t)width*4 || stride>65536)
        return -EINVAL;
    uint64_t end=(uint64_t)offset+(uint64_t)(height-1)*stride+(uint64_t)width*4;
    uint64_t packed=(uint64_t)width*height*4;
    if(end<offset || end>bytes || packed>SIZE_MAX) return -EINVAL;
    uint8_t *copy=malloc((size_t)packed);
    if(!copy) return -ENOMEM;
    for(uint32_t y=0;y<height;y++) {
        const uint8_t *src=pixels+(uint64_t)offset+(uint64_t)y*stride;
        uint8_t *dst=copy+(size_t)y*width*4;
        memcpy(dst,src,(size_t)width*4);
        if(format==2)
            for(uint32_t x=0;x<width;x++) dst[(size_t)x*4+3]=0xff;
    }
    pthread_mutex_lock(&fb->mu);
    uint8_t *old=fb->gpu_host;
    fb->gpu_host=copy;fb->gpu_width=width;fb->gpu_height=height;
    fb->gpu_stride=width*4;fb->gpu_format=format;fb->gpu_active=1;
    pthread_mutex_unlock(&fb->mu);
    free(old);
    return 0;
}

void hv_fb_display_clear_gpu(HvFbDisplay *fb) {
    if(!fb) return;
    pthread_mutex_lock(&fb->mu);
    uint8_t *old=fb->gpu_host;
    fb->gpu_host=NULL;fb->gpu_width=fb->gpu_height=fb->gpu_stride=fb->gpu_format=0;
    fb->gpu_active=0;
    pthread_mutex_unlock(&fb->mu);
    free(old);
}
