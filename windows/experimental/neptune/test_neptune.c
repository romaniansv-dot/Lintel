/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "neptune_bridge.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static unsigned capsize=16, creates, destroys, submits, fail_create;
static void cap(uint32_t id,uint32_t *v,uint32_t *s) {assert(id==7);*v=0;*s=capsize;}
static void fill(uint32_t id,uint32_t v,void *p) {assert(id==7 && v==0);((unsigned char *)p)[0]=9;}
static int create(uint32_t id,uint32_t flags,uint32_t len,const char *name) {
    assert(id && flags==7 && len==4 && !memcmp(name,"test",4)); creates++;return fail_create ? 5 : 0;
}
static void destroy(uint32_t id) { assert(id);destroys++; }
static int submit(void *p,int id,int words) {assert(((uintptr_t)p&7)==0 && id==10 && words==2);assert(((unsigned char *)p)[0]==1);submits++;return 0;}
int main(void) {
    LintelNeptuneApi api={.get_cap_set=cap,.fill_caps=fill,
        .context_create_with_flags=create,.context_destroy=destroy,.submit_cmd=submit};LintelNeptune n={0};unsigned char out[32], data[9]={0,1,2,3,4,5,6,7,8};
    capsize=0;assert(lintel_neptune_open(&n,&api) && !n.ready);
    capsize=LINTEL_NEPTUNE_MAX_CAP_BYTES+1;assert(lintel_neptune_open(&n,&api));
    capsize=16;assert(!lintel_neptune_open(&n,&api));
    assert(lintel_neptune_caps(&n,1,out,sizeof out));assert(lintel_neptune_caps(&n,0,out,15));
    memset(out,0xff,sizeof out);assert(!lintel_neptune_caps(&n,0,out,sizeof out) && out[0]==9 && out[1]==0 && out[16]==0xff);
    assert(lintel_neptune_submit(&n,10,data+1,8));
    fail_create=1;assert(lintel_neptune_context_create(&n,10,"test",4)==5);
    fail_create=0;assert(!lintel_neptune_context_create(&n,10,"test",4));
    assert(lintel_neptune_context_create(&n,10,"test",4));
    assert(lintel_neptune_submit(&n,10,data+1,7));
    assert(!lintel_neptune_submit(&n,10,data+1,8) && submits==1);
    assert(!lintel_neptune_context_destroy(&n,10));assert(lintel_neptune_context_destroy(&n,10));
    assert(!lintel_neptune_context_create(&n,11,"test",4));lintel_neptune_close(&n);
    assert(creates==3 && destroys==2 && !n.ready);puts("Neptune bridge mock tests passed");
}
