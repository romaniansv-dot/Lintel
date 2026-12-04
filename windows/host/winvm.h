/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HV_WINVM_H
#define HV_WINVM_H

#include <stddef.h>
#include <stdint.h>

#include "winvirt.h"

typedef struct HvWinVmConfig {
    const char *code_fd;      /* 64 MB EDK2 UEFI firmware (read-only) */
    const char *vars_fd;      /* 64 MB UEFI NVRAM (read/write persistent) */
    const char *disk0;        /* Primary NVMe disk image (raw or .hvsparse) */
    const char *disk1;        /* Optional secondary/installer NVMe disk image (read-only) */
    const char *share_dir;    /* Optional host folder shared over WebDAV at http://10.0.2.4/ */
    const char *share_sock;   /* Path for internal WebDAV Unix domain socket */
    int ncpus;
    uint64_t ram_mb;
    size_t jit_bytes;
    void *jit_rx;             /* Optional split RX/RW JIT pointers for iOS TXM */
    void *jit_rw;
    void *prealloc_ram;       /* Optional pre-allocated Guest RAM; caller MUST retain through process exit (ledger-exempt on iOS). */
    int no_net;
    int enable_sound;
    int log;
    int stats_interval;
    int disk1_writable;       /* Only for a disposable app-owned copy; default read-only. */
    uint32_t display_width, display_height; /* Optional experimental GOP request, boot-time only. */
} HvWinVmConfig;
typedef void (*HvWinVmOwnerPoll)(void);

int hv_winvm_create(const HvWinVmConfig *cfg, char *err, size_t errlen);
void hv_winvm_start(int spawn_cpu0, void (*on_exit)(int reason));
int hv_winvm_run_cpu0(void);
void hv_winvm_stop(void);
void hv_winvm_power_button(void);
void hv_winvm_flush_disks(void);
/* Install an owner-loop callback. It runs on CPU 0 with dev_mu released and
 * may safely request a machine-wide guest pause for experimental GPU work. */
void hv_winvm_set_owner_poll(HvWinVmOwnerPoll poll);

/* Display & screenshot hooks (any thread) */
void hv_winvm_set_display_layer(void *ca_metal_layer);
int hv_winvm_display_size(uint32_t *w, uint32_t *h);
uint64_t hv_winvm_display_frames(void);
int hv_winvm_save_png(const char *path);

/* Input hooks (any thread) */
void hv_winvm_key_hid(uint8_t usage, int down);
void hv_winvm_key_linux(uint16_t code, int down);
/* Normalized tablet pointer: x_norm, y_norm in [0.0, 1.0] mapped to 0..32767;
 * buttons: bit0=Left, bit1=Right, bit2=Middle; wheel: -127..127. */
void hv_winvm_tablet(double x_norm, double y_norm, uint8_t buttons, int8_t wheel);
void hv_winvm_send_ctrl_alt_del(void);
void hv_winvm_usb_stats(int *kbd_ready, int *tab_ready, uint64_t *delivered);
void hv_winvm_engine_stats(uint64_t *jit_used_bytes, uint64_t *jit_cap_bytes,
                           uint64_t *jit_full_flushes, uint64_t *wfi_ticks);
int hv_winvm_share_up(void);

/* Concrete NbMemory-compatible callbacks for this single-boot process-owned
 * engine only. Success validates the ENTIRE writable RAM span, excluding ROM,
 * MMIO, holes, wrapped and cross-region ranges. Engine publication is acquire/
 * release synchronized; the RAM table is immutable afterward. Output pointers
 * are cleared on failure. opaque is unused; successful lease names the static
 * process owner. Unpin does NOT free mappings: all WinVM RAM remains allocated
 * until process exit. Stop is NOT a CPU join/GPU quiescence/cleanup operation.
 * Do not reuse for a remappable/reusable VM or free/mutate the returned raw
 * machine independently. These callbacks alone enable no device or aperture. */
int hv_winvm_pin_guest_ram(void *opaque, uint64_t pa, size_t len,
                          void **host, void **lease);
void hv_winvm_unpin_guest_ram(void *opaque, void *lease);

HvMachine *hv_winvm_machine(void);
HvWinVirt *hv_winvm_board(void);
const char *hv_winvm_reason_name(int reason);

#endif
