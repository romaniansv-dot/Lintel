#ifndef LINTEL_DISPLAY_REQUEST_H
#define LINTEL_DISPLAY_REQUEST_H
#include <math.h>
#include <stdint.h>
static inline uint32_t lintel_display_gcd(uint32_t a, uint32_t b) {
    while (b) { uint32_t t = a % b; a = b; b = t; }
    return a;
}
// Choose a bounded boot-time framebuffer, ideally an exact screen aspect ratio.
static inline int lintel_display_request(double points_w, double points_h, double device_scale,
                                          uint32_t *out_w, uint32_t *out_h) {
    if (!out_w || !out_h) return 0;
    *out_w = 0; *out_h = 0;
    if (!(points_w > 0 && points_h > 0 && device_scale > 0) ||
        !isfinite(points_w) || !isfinite(points_h) || !isfinite(device_scale)) return 0;
    double w = points_w * device_scale, h = points_h * device_scale;
    if (!isfinite(w) || !isfinite(h) || w < 320 || h < 240 || w > 65535 || h > 65535) return 0;
    uint32_t pw = (uint32_t)llround(w), ph = (uint32_t)llround(h);
    uint32_t gcd = lintel_display_gcd(pw, ph), unitw = pw/gcd, unith = ph/gcd;
    uint32_t k = 1920 / (unitw > unith ? unitw : unith);
    if (k > gcd) k = gcd;
    uint32_t rw = unitw*k, rh = unith*k;
    // Avoid a very small exact-ratio mode on unusual screen dimensions.
    if (rw < 320 || rh < 240 || (rw > rh ? rw : rh) < 1280) {
        double factor = fmin(1.0, fmin(1920.0 / w, 1920.0 / h));
        rw = (uint32_t)llround(w * factor); rh = (uint32_t)llround(h * factor);
    }
    if (rw < 320 || rh < 240) return 0;
    *out_w = rw; *out_h = rh;
    return 1;
}
#endif
