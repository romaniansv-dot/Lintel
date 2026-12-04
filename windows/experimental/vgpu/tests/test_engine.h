/* SPDX-License-Identifier: GPL-2.0-or-later
 * Test ONLY the engine RAM lookup and PCI bus registration/interrupt edges.
 * The real PCI device layout, VirtIO parser and GPU command code are compiled. */
#ifndef LINTEL_VGPU_TEST_ENGINE_H
#define LINTEL_VGPU_TEST_ENGINE_H
#define HENGEVM_MACHINE_H
#define HENGEVM_GICV3_H
#include <stdint.h>
#include <stddef.h>
typedef struct HvMachine {uint8_t *ram;size_t size;} HvMachine;
typedef struct HvRam {uint64_t pa,size;uint8_t *host;int readonly;} HvRam;
HvRam *hv_ram_lookup(HvMachine *,uint64_t);
typedef struct HvGic HvGic;
typedef struct HvGicIts HvGicIts;
void *hv_phys_ptr(HvMachine *,uint64_t,uint64_t);
void hv_dev_lock(HvMachine *);
void hv_dev_unlock(HvMachine *);
void hv_machine_wake(HvMachine *);
int hv_machine_pause_guest(HvMachine *);
int hv_machine_resume_guest(HvMachine *);
#endif
