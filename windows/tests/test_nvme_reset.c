/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nvme.h"

/* Only the interrupt hooks are needed for the isolated controller reset. */
int hv_pci_msix_enabled(const HvPciDev *d) { (void)d; return 0; }
static int last_intx = -1;
void hv_pci_set_intx(HvPciDev *d, int level) { (void)d; last_intx = level; }

int main(void) {
    HvNvme nv = {0};
    HvDisk disk = {.fd = 9, .size = 65536};
    nv.disk = &disk;
    assert(pthread_mutex_init(&nv.mu, NULL) == 0);
    nv.cap = 123; nv.vs = 456;
    nv.cc = nv.csts = nv.intms = nv.aqa = 1;
    nv.asq = 0x1234000; nv.acq = 0x5678000;
    nv.temp_thresh = 42; nv.arb_feat = nv.pm_feat = 2;
    nv.vwc_feat = 0; nv.num_queues_feat = 3;
    nv.sq[1].valid = nv.cq[1].valid = nv.cq[1].ien = nv.cq[1].irq_pending = 1;
    nv.wr_bytes = 64; nv.rd_bytes = 128;
    hv_nvme_system_reset(NULL);
    hv_nvme_system_reset(&nv);
    assert(last_intx == 0);
    assert(!nv.cc && !nv.csts && !nv.intms && !nv.aqa && !nv.asq && !nv.acq);
    for (int i = 0; i < HV_NVME_MAX_QUEUES; i++) {
        HvNvmeSq sq = {0}; HvNvmeCq cq = {0};
        assert(!memcmp(&nv.sq[i], &sq, sizeof sq));
        assert(!memcmp(&nv.cq[i], &cq, sizeof cq));
    }
    assert(nv.temp_thresh == 358 && !nv.arb_feat && !nv.pm_feat && nv.vwc_feat == 1);
    assert(nv.num_queues_feat == ((15u << 16) | 15u));
    assert(nv.disk == &disk && disk.fd == 9 && disk.size == 65536);
    assert(nv.cap == 123 && nv.vs == 456 && nv.wr_bytes == 64 && nv.rd_bytes == 128);
    hv_nvme_system_reset(&nv);
    assert(!nv.cc && !nv.csts && nv.disk == &disk);
    pthread_mutex_destroy(&nv.mu);
    puts("NVMe system reset preserves disk and clears stale controller state");
}
