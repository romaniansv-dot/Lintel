#ifndef LINTEL_FB_GEOMETRY_H
#define LINTEL_FB_GEOMETRY_H
#include <math.h>
// The rendered quad may extend beyond the viewport in fill mode; Metal clips it.
static inline void hv_fb_vertex_scale(double dw, double dh, double sw, double sh, int fill, float out[2]) {
    out[0] = 1.0f; out[1] = 1.0f;
    if (!(dw > 0 && dh > 0 && sw > 0 && sh > 0) ||
        !isfinite(dw) || !isfinite(dh) || !isfinite(sw) || !isfinite(sh)) return;
    double ratio = (dw / dh) / (sw / sh);
    if (!isfinite(ratio) || ratio <= 0) return;
    if (fill) {
        if (ratio > 1) out[1] = (float)ratio;
        else out[0] = (float)(1 / ratio);
    } else {
        if (ratio > 1) out[0] = (float)(1 / ratio);
        else out[1] = (float)ratio;
    }
}
#endif
