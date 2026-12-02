#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned outstanding;
static int fail_alloc;
static void *test_alloc(size_t n) {
    if (fail_alloc) return NULL;
    void *p = malloc(n);
    if (p) outstanding++;
    return p;
}
static void test_free(void *p) {
    assert(p && outstanding > 0);
    outstanding--;
    free(p);
}
#define HV_ALTSTACK_ALLOC test_alloc
#define HV_ALTSTACK_FREE test_free
#include "cpu_altstack.h"

int main(void) {
    stack_t original;
    assert(sigaltstack(NULL, &original) == 0);
    void *prior_mem = malloc(1u << 16);
    assert(prior_mem);
    stack_t prior = {.ss_sp = prior_mem, .ss_size = 1u << 16, .ss_flags = 0};
    assert(sigaltstack(&prior, NULL) == 0);
    for (int i = 0; i < 1000; ++i) {
        HvCpuAltStack slot;
        assert(hv_cpu_altstack_install(&slot, 1u << 16));
        assert(outstanding == 1);
        stack_t now;
        assert(sigaltstack(NULL, &now) == 0 && now.ss_sp == slot.memory);
        assert(hv_cpu_altstack_restore(&slot));
        assert(outstanding == 0);
        assert(sigaltstack(NULL, &now) == 0 && now.ss_sp == prior_mem);
        assert(hv_cpu_altstack_restore(&slot));
    }
    HvCpuAltStack slot;
    fail_alloc = 1;
    assert(!hv_cpu_altstack_install(&slot, 1u << 16));
    assert(hv_cpu_altstack_restore(&slot));
    assert(outstanding == 0);
    fail_alloc = 0;
    /* Too-small stacks are rejected; their allocations must still be freed. */
    assert(!hv_cpu_altstack_install(&slot, 1));
    assert(outstanding == 0);
    assert(sigaltstack(&original, NULL) == 0);
    free(prior_mem);
    puts("CPU alternate stack: 1000 restart cycles and failure cleanup passed");
    return 0;
}
