/* SPDX-License-Identifier: GPL-2.0-or-later
 * Compile against host Linux UAPI, never substitute guessed local structures.
 * Decoder remains bytewise little-endian and does not cast unaligned packets.
 */
#include <linux/virtio_gpu.h>
#include <stddef.h>
#include <stdio.h>
#define SIZE(t,n) _Static_assert(sizeof(struct t)==(n),#t " size")
#define OFFSET(t,f,n) _Static_assert(offsetof(struct t,f)==(n),#t "." #f)
SIZE(virtio_gpu_ctrl_hdr,24);
OFFSET(virtio_gpu_ctrl_hdr,ctx_id,16);
OFFSET(virtio_gpu_ctrl_hdr,ring_idx,20);
SIZE(virtio_gpu_resource_create_blob,56);
OFFSET(virtio_gpu_resource_create_blob,resource_id,24);
OFFSET(virtio_gpu_resource_create_blob,blob_mem,28);
OFFSET(virtio_gpu_resource_create_blob,blob_flags,32);
OFFSET(virtio_gpu_resource_create_blob,nr_entries,36);
OFFSET(virtio_gpu_resource_create_blob,blob_id,40);
OFFSET(virtio_gpu_resource_create_blob,size,48);
SIZE(virtio_gpu_mem_entry,16);
OFFSET(virtio_gpu_mem_entry,length,8);
SIZE(virtio_gpu_resource_map_blob,40);
OFFSET(virtio_gpu_resource_map_blob,offset,32);
SIZE(virtio_gpu_resource_unmap_blob,32);
SIZE(virtio_gpu_resp_map_info,32);
OFFSET(virtio_gpu_resp_map_info,map_info,24);
SIZE(virtio_gpu_ctx_resource,32);
SIZE(virtio_gpu_resource_unref,32);
SIZE(virtio_gpu_ctx_create,96);
OFFSET(virtio_gpu_ctx_create,nlen,24);
OFFSET(virtio_gpu_ctx_create,context_init,28);
OFFSET(virtio_gpu_ctx_create,debug_name,32);
SIZE(virtio_gpu_ctx_destroy,24);
SIZE(virtio_gpu_cmd_submit,32);
OFFSET(virtio_gpu_cmd_submit,size,24);
SIZE(virtio_gpu_get_capset_info,32);
SIZE(virtio_gpu_get_capset,32);
SIZE(virtio_gpu_resp_capset_info,40);
SIZE(virtio_gpu_set_scanout_blob,96);
OFFSET(virtio_gpu_set_scanout_blob,r,24);
OFFSET(virtio_gpu_set_scanout_blob,scanout_id,40);
OFFSET(virtio_gpu_set_scanout_blob,resource_id,44);
OFFSET(virtio_gpu_set_scanout_blob,width,48);
OFFSET(virtio_gpu_set_scanout_blob,padding,60);
OFFSET(virtio_gpu_set_scanout_blob,strides,64);
OFFSET(virtio_gpu_set_scanout_blob,offsets,80);
SIZE(virtio_gpu_resource_flush,48);
OFFSET(virtio_gpu_resource_flush,resource_id,40);
_Static_assert(VIRTIO_GPU_CMD_RESOURCE_CREATE_BLOB==0x10c,"create blob opcode");
_Static_assert(VIRTIO_GPU_CMD_RESOURCE_MAP_BLOB==0x208,"map blob opcode");
_Static_assert(VIRTIO_GPU_CMD_RESOURCE_UNMAP_BLOB==0x209,"unmap blob opcode");
_Static_assert(VIRTIO_GPU_CMD_CTX_ATTACH_RESOURCE==0x202,"attach opcode");
_Static_assert(VIRTIO_GPU_CMD_CTX_DETACH_RESOURCE==0x203,"detach opcode");
_Static_assert(VIRTIO_GPU_CMD_RESOURCE_UNREF==0x102,"unref opcode");
_Static_assert(VIRTIO_GPU_CMD_SUBMIT_3D==0x207,"submit opcode");
_Static_assert(VIRTIO_GPU_RESP_OK_MAP_INFO==0x1106,"map response opcode");
_Static_assert(VIRTIO_GPU_BLOB_FLAG_USE_MAPPABLE==1,"mappable flag");
_Static_assert(VIRTIO_GPU_BLOB_FLAG_USE_SHAREABLE==2,"shareable flag");
_Static_assert(VIRTIO_GPU_BLOB_FLAG_USE_CROSS_DEVICE==4,"cross-device flag");
_Static_assert(VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM==1,"BGRA8 format");
_Static_assert(VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM==2,"BGRX8 format");
int main(void) {puts("PASS: VirtIO GPU decoder layouts/opcodes checked against Linux UAPI");return 0;}
