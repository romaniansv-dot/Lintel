#ifndef WINVM_FB_DISPLAY_H
#define WINVM_FB_DISPLAY_H

#include <pthread.h>
#include <stdint.h>

typedef struct HvMachine HvMachine;
typedef struct HvFwCfg HvFwCfg;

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

    /* Metal presenter handle (created lazily by fb_metal.m) */
    void *metal;
} HvFbDisplay;

HvFbDisplay *hv_fb_display_create(HvMachine *m, HvFwCfg *fw_cfg);
/* Thread-safe snapshot of current scanout pointer and dimensions; returns 0 if active, -1 if not yet set. */
int hv_fb_display_get_frame(HvFbDisplay *fb, const uint8_t **pixels, uint32_t *w, uint32_t *h, uint32_t *stride);

enum {
    HV_FB_METAL_UNAVAILABLE = 0,
    HV_FB_METAL_READY = 1,
    HV_FB_METAL_ACTIVE = 2,
    HV_FB_METAL_RESOURCE_LIMIT = 3,
    HV_FB_METAL_COMMAND_ERROR = 4
};

typedef struct HvFbMetalStats {
    int state;
    char device_name[128];
    uint64_t submitted;
    uint64_t completed; /* GPU-completed commands, not scanout/refresh count */
    uint64_t skipped_busy;
    uint64_t uploaded_bytes; /* Visible bytes submitted to GPU blits */
    uint64_t command_failures;
} HvFbMetalStats;

/* Metal layer presentation & PNG screenshot helpers (implemented in devices/fb_metal.m) */
void hv_fb_metal_get_stats(HvFbDisplay *fb, HvFbMetalStats *out);
void hv_fb_metal_set_layer(HvFbDisplay *fb, void *ca_metal_layer);
uint64_t hv_fb_metal_frames(HvFbDisplay *fb);
int hv_fb_save_png(HvFbDisplay *fb, const char *path);

#endif
