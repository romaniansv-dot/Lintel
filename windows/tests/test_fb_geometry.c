#include "fb_geometry.h"
#include <assert.h>
#include <stdio.h>
static void check(double dw,double dh,double sw,double sh,int fill) {
    float s[2]; hv_fb_vertex_scale(dw,dh,sw,sh,fill,s);
    double width=dw*s[0],height=dh*s[1];
    assert(fabs(width/height-sw/sh)<0.00001);
    if(fill) { assert(width+0.001>=dw && height+0.001>=dh); }
    else { assert(width<=dw+0.001 && height<=dh+0.001); }
}
int main(void) {
    for(int fill=0;fill<=1;fill++) {
        check(844,390,800,600,fill); check(390,844,800,600,fill);
        check(1024,768,800,600,fill); check(1920,1080,1920,1080,fill);
    }
    float s[2]; hv_fb_vertex_scale(0, 1, 1, 1, 1, s); assert(s[0]==1 && s[1]==1);
    puts("Framebuffer fit/fill geometry passed");
}
