/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LINTEL_VGPU_FB_PRESENT_H
#define LINTEL_VGPU_FB_PRESENT_H
#include "device_control.h"

/* LintelDeviceHost.present_blob callback for the existing locked Metal
 * framebuffer. Set host.opaque to the HvFbDisplay*. */
int lintel_fb_present_blob(void *, const LintelGpuScanout *,
                           const uint8_t *, uint64_t);
#endif