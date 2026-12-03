/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "xhci.h"

int hv_pci_msix_enabled(const HvPciDev *d) { (void)d; return 0; }
void hv_pci_set_intx(HvPciDev *d, int level) { (void)d; assert(!level); }
void hv_machine_wake(HvMachine *m) { (void)m; }

int main(void) {
    HvXhci x = {0};
    assert(!pthread_mutex_init(&x.mu, NULL));
    hv_xhci_key(&x, 4, 1);
    hv_xhci_key(&x, 4, 0);
    assert(x.rtail - x.rhead == 2);
    assert(x.reports[0][2] == 4 && x.reports[1][2] == 0);
    hv_xhci_key(&x, 0xe1, 1);
    x.tab_state[0] = 1; x.thead = 0; x.ttail = 1;
    x.kbd_slot = 1; x.tab_slot = 2;
    hv_xhci_system_reset(&x);
    assert(x.rtail == x.rhead && x.ttail == x.thead);
    uint8_t zero[8] = {0};
    assert(!memcmp(x.state, zero, sizeof x.state));
    assert(!memcmp(x.tab_state, zero, sizeof x.tab_state));
    assert(!x.kbd_slot && !x.tab_slot && x.usbsts == 1);
    for (int i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_key(&x, 4, 1);
    hv_xhci_key(&x, 4, 0); /* overflow: the release must survive */
    assert(x.rtail - x.rhead == 1);
    assert(!memcmp(x.reports[x.rhead % HV_XHCI_REPORTS], zero, 8));
    hv_xhci_system_reset(NULL);
    pthread_mutex_destroy(&x.mu);
    puts("xHCI input reset and release-on-overflow checks passed");
}
