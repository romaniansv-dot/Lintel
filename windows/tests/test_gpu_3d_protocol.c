/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu_3d_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned created, destroyed, submissions;
static int info(void *p, uint32_t i, uint32_t *id, uint32_t *v, uint32_t *n) { (void)p; if (i) return -1; *id=9; *v=2; *n=4; return 0; }
static int caps(void *p, uint32_t id, uint32_t v, void *out, uint32_t n) { (void)p; assert(id==9 && v==2 && n==4); memcpy(out,"caps",4); return 0; }
static int create(void *p, uint32_t id, uint32_t init, const char *name, uint32_t n) { (void)p; assert(id && init==9 && n==4 && !memcmp(name,"test",4)); created++; return 0; }
static void destroy(void *p, uint32_t id) { (void)p; assert(id); destroyed++; }
static int submit(void *p, uint32_t id, const void *cmd, uint32_t n) { (void)p; assert(id==7 && n==4 && !memcmp(cmd,"draw",4)); submissions++; return 0; }
static void w32(unsigned char *p, unsigned v) { for(int i=0;i<4;i++) p[i]=(v>>(8*i))&255; }
static unsigned r32(unsigned char *p) { return p[0] | p[1]<<8 | p[2]<<16 | p[3]<<24; }
static size_t go(LintelGpu3dProtocol *g, unsigned char *in, size_t n, unsigned char *out, size_t cap, unsigned want) {
    size_t r=lintel_gpu_3d_command(g,in,n,out,cap); assert(r>=24 && r32(out)==want); return r;
}
int main(void) {
    LintelGpu3dProtocol g; LintelGpu3dBackend b={0,info,caps,create,destroy,submit}; unsigned char in[128]={0}, out[128]={0};
    assert(lintel_gpu_3d_init(&g,&b)==0);
    w32(in,0x108); assert(go(&g,in,32,out,sizeof out,0x1102)==40 && r32(out+24)==9 && r32(out+32)==4);
    w32(in,0x109); w32(in+24,9); w32(in+28,2); assert(go(&g,in,32,out,sizeof out,0x1103)==28 && !memcmp(out+24,"caps",4));
    w32(in+28,3); go(&g,in,32,out,sizeof out,0x1205); w32(in+28,2); go(&g,in,32,out,27,0x1205);
    memset(in,0,sizeof in); w32(in,0x200); w32(in+16,7); w32(in+24,4); w32(in+28,9); memcpy(in+32,"test",4);
    go(&g,in,96,out,sizeof out,0x1100); assert(created==1); go(&g,in,96,out,sizeof out,0x1205); assert(created==1);
    memset(in,0,sizeof in); w32(in,0x207); w32(in+16,7); w32(in+24,4); memcpy(in+32,"draw",4);
    go(&g,in,36,out,sizeof out,0x1100); assert(submissions==1);
    go(&g,in,35,out,sizeof out,0x1205); w32(in+24,3); go(&g,in,36,out,sizeof out,0x1205);
    w32(in+24,4); w32(in+4,1); go(&g,in,36,out,sizeof out,0x1205); assert(submissions==1); w32(in+4,0);
    w32(in,0x201); go(&g,in,24,out,sizeof out,0x1100); assert(destroyed==1); go(&g,in,24,out,sizeof out,0x1204);
    assert(lintel_gpu_3d_command(&g,in,23,out,sizeof out)==0); assert(lintel_gpu_3d_command(&g,in,24,out,23)==0);
    memset(in,0,sizeof in); w32(in,0x200); w32(in+16,7); w32(in+24,4); w32(in+28,9); memcpy(in+32,"test",4); go(&g,in,96,out,sizeof out,0x1100);
    lintel_gpu_3d_reset(&g); assert(destroyed==2); lintel_gpu_3d_reset(&g); assert(destroyed==2);
    /* Fill the bounded context table; one more must fail without calling the backend. */
    for (unsigned i=1;i<=LINTEL_GPU_MAX_CONTEXTS;i++) {
        w32(in+16,i); go(&g,in,96,out,sizeof out,0x1100);
    }
    unsigned before=created; w32(in+16,1000); go(&g,in,96,out,sizeof out,0x1201); assert(created==before);
    lintel_gpu_3d_reset(&g); assert(destroyed==2+LINTEL_GPU_MAX_CONTEXTS);
    /* Reject invalid context names and wire sizes without creating anything. */
    w32(in+16,55); w32(in+24,65); go(&g,in,96,out,sizeof out,0x1205); assert(created==before);
    w32(in+24,4); go(&g,in,95,out,sizeof out,0x1205); assert(created==before);
    puts("PASS: GPU 3D protocol parsing (mock backend only)"); return 0;
}
