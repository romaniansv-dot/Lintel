#include "lintel_display_request.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    uint32_t w,h;
    assert(lintel_display_request(874,402,3,&w,&h)); assert(w==1748 && h==804);
    assert(lintel_display_request(1024,768,2,&w,&h)); assert(w==1920 && h==1440);
    assert(lintel_display_request(402,874,3,&w,&h)); assert(w==804 && h==1748);
    assert(lintel_display_request(873,401,3,&w,&h)); assert(w<=1920 && h<=1920 && fabs((double)w/h-873.0/401.0)<0.005);
    assert(!lintel_display_request(0,800,2,&w,&h)); assert(!w && !h);
    assert(!lintel_display_request(INFINITY,800,2,&w,&h));
    puts("Screen-matched resolution request passed");
}
