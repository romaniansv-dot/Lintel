/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu_3d_virgl.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int calls;
void virgl_renderer_get_cap_set(uint32_t id,uint32_t *v,uint32_t *n){*v=2;*n=id==9?4:0;}
void virgl_renderer_fill_caps(uint32_t id,uint32_t v,void *p){assert(id==9&&v==2);memcpy(p,"caps",4);}
int virgl_renderer_context_create_with_flags(uint32_t id,uint32_t flags,uint32_t len,const char *name){assert(id==7&&flags==9&&len==4&&!memcmp(name,"test",4));calls++;return 0;}
void virgl_renderer_context_destroy(uint32_t id){assert(id==7);calls++;}
int virgl_renderer_submit_cmd(void *p,int id,int n){assert(id==7&&n==1&&!memcmp(p,"draw",4));calls++;return 0;}
static void w32(unsigned char *p,unsigned x){for(int i=0;i<4;i++)p[i]=(x>>(8*i))&255;}
static unsigned r32(const unsigned char *p){return (unsigned)p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24;}
static void command(LintelGpu3dProtocol *g,unsigned char *in,size_t n,unsigned expect){unsigned char out[128];assert(lintel_gpu_3d_command(g,in,n,out,sizeof out)>=24);assert(r32(out)==expect);}
int main(void){LintelGpuVirgl v; LintelGpu3dBackend b; LintelGpu3dProtocol g; unsigned char in[128]={0};
 assert(lintel_gpu_virgl_backend(&v,8,&b)==-1); assert(lintel_gpu_virgl_backend(&v,9,&b)==0); assert(lintel_gpu_3d_init(&g,&b)==0);
 w32(in,0x200);w32(in+16,7);w32(in+24,4);w32(in+28,9);memcpy(in+32,"test",4);command(&g,in,96,0x1100);
 memset(in,0,sizeof in);w32(in,0x207);w32(in+16,7);w32(in+24,4);memcpy(in+32,"draw",4);command(&g,in,36,0x1100);
 w32(in,0x201);command(&g,in,24,0x1100);assert(calls==3);
 puts("PASS: virgl adapter dispatch (fake ABI only)");return 0;}
