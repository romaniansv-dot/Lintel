#ifndef WINVM_FB_DISPLAY_H
#define WINVM_FB_DISPLAY_H

#include <pthread.h>
#include <stdint.h>

#include "fw_cfg.h"
#include "machine.h"
#include "pcie.h"

/* Linear framebuffer display supporting QEMU `ramfb` (etc/ramfb in fw_cfg, used by
   EDK2 ArmVirtQemu GOP -> winload.efi -> Windows 11 BasicDisplay.sys + DWM)
   as well as optional VBE/bochs scanout. Zero MMIO exits per pixel write! */

typedef struct HvFbDisplay {
    HvMachine *m;
    pthread_mutex_t mu;

    /* Active scanout geometry (protected by mu) */
    uint64_t fb_pa;
    const uint8_t *fb_host;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t fourcc; /* DRM fourcc, e.g. XR24 / AR24 (32-bit BGRX) */
    int active;

    /* Owned, tightly packed BGRA frame published from the experimental
     * VirtIO-GPU blob scanout path. Protected by mu; the Metal presenter holds
     * mu while reading so replacement/free cannot race a texture upload. */
    uint8_t *gpu_host;
    uint32_t gpu_width, gpu_height, gpu_stride, gpu_format;
    int gpu_active;

    /* Metal presenter handle (created lazily by fb_metal.m) */
    void *metal;
} HvFbDisplay;

HvFbDisplay *hv_fb_display_create(HvMachine *m, HvFwCfg *fw_cfg);
/* Thread-safe snapshot of current scanout pointer and dimensions; returns 0 if active, -1 if not yet set. */
int hv_fb_display_get_frame(HvFbDisplay *fb, const uint8_t **pixels, uint32_t *w, uint32_t *h, uint32_t *stride);
/* Locked form: leaves fb->mu held until unlock_frame; pointer is valid only
 * while held. Use around hashing/copying/uploading frame bytes. */
int hv_fb_display_lock_frame(HvFbDisplay *fb, const uint8_t **pixels,
                             uint32_t *w, uint32_t *h, uint32_t *stride);
void hv_fb_display_unlock_frame(HvFbDisplay *fb);
/* Copy a validated single-plane VirtIO BGRA8(1)/BGRX8(2) scanout snapshot.
 * bytes covers pixels[0..bytes); offset and stride are checked. NULL frame
 * disables GPU scanout and falls back to RAMFB when one is configured. */
int hv_fb_display_publish_gpu(HvFbDisplay *fb, const uint8_t *pixels,
                              uint64_t bytes, uint32_t width, uint32_t height,
                              uint32_t stride, uint32_t offset, uint32_t format);
void hv_fb_display_clear_gpu(HvFbDisplay *fb);

/* Metal layer presentation & PNG screenshot helpers (implemented in devices/fb_metal.m) */
/* Temporarily favor responsive scanout after guest input, from any thread. */
void hv_fb_metal_input_activity(void);
void hv_fb_metal_set_layer(HvFbDisplay *fb, void *ca_metal_layer);
uint64_t hv_fb_metal_frames(HvFbDisplay *fb);
int hv_fb_save_png(HvFbDisplay *fb, const char *path);

#endif
