/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HV_CPU_ALTSTACK_H
#define HV_CPU_ALTSTACK_H

#include <signal.h>
#include <stddef.h>
#include <stdlib.h>

#ifndef HV_ALTSTACK_ALLOC
#define HV_ALTSTACK_ALLOC malloc
#endif
#ifndef HV_ALTSTACK_FREE
#define HV_ALTSTACK_FREE free
#endif

typedef struct {
    void *memory;
    stack_t previous;
} HvCpuAltStack;

/* Called and cleaned up on the same vCPU thread. Preserve any prior stack. */
static inline int hv_cpu_altstack_install(HvCpuAltStack *state, size_t bytes) {
    state->memory = NULL;
    void *memory = HV_ALTSTACK_ALLOC(bytes);
    if (!memory) return 0;
    stack_t next = {.ss_sp = memory, .ss_size = bytes, .ss_flags = 0};
    if (sigaltstack(&next, &state->previous) != 0) {
        HV_ALTSTACK_FREE(memory);
        return 0;
    }
    state->memory = memory;
    return 1;
}

static inline int hv_cpu_altstack_restore(HvCpuAltStack *state) {
    if (!state->memory) return 1;
    /* Never free a stack which may still be registered with the kernel. */
    if (sigaltstack(&state->previous, NULL) != 0) return 0;
    HV_ALTSTACK_FREE(state->memory);
    state->memory = NULL;
    return 1;
}
#endif
