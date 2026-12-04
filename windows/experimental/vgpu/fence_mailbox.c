/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "fence_mailbox.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#define MAILBOX_CAPACITY 256u
typedef struct {uint32_t ctx,ring;uint64_t cookie;} FenceEvent;
struct LintelFenceMailbox {
    pthread_mutex_t mutex;
    FenceEvent events[MAILBOX_CAPACITY];
    unsigned head,count;
    int overflow;
    void (*wake)(void *);
    void *wake_opaque;
};
LintelFenceMailbox *lintel_fence_mailbox_create(void (*wake)(void *),void *opaque) {
    LintelFenceMailbox *m=calloc(1,sizeof *m);if(!m) return NULL;
    if(pthread_mutex_init(&m->mutex,NULL)) {free(m);return NULL;}
    m->wake=wake;m->wake_opaque=opaque;return m;
}
void lintel_fence_mailbox_callback(void *opaque,uint32_t ctx,uint32_t ring,uint64_t cookie) {
    LintelFenceMailbox *m=opaque;if(!m) return;
    pthread_mutex_lock(&m->mutex);
    if(m->count==MAILBOX_CAPACITY) m->overflow=1;
    else if(!m->overflow) {
        m->events[(m->head+m->count)%MAILBOX_CAPACITY]=(FenceEvent){ctx,ring,cookie};
        m->count++;
    }
    pthread_mutex_unlock(&m->mutex);
    if(m->wake) m->wake(m->wake_opaque);
}
int lintel_fence_mailbox_pump(LintelFenceMailbox *m,LintelVGpu *g) {
    if(!m || !g) return -EINVAL;
    pthread_mutex_lock(&m->mutex);
    int already_overflowed=m->overflow;
    pthread_mutex_unlock(&m->mutex);
    if(already_overflowed) {lintel_vgpu_quarantine(g);return -EOVERFLOW;}
    /* Poll may invoke the renderer callback synchronously. The callback only
     * locks this mailbox, never re-enters the frontend's device mutex. */
    lintel_vgpu_poll(g);
    FenceEvent events[MAILBOX_CAPACITY];unsigned count=0;
    pthread_mutex_lock(&m->mutex);
    int overflow=m->overflow;
    if(!overflow) {
        count=m->count;
        for(unsigned i=0;i<count;i++) events[i]=m->events[(m->head+i)%MAILBOX_CAPACITY];
        m->head=(m->head+count)%MAILBOX_CAPACITY;m->count=0;
    }
    pthread_mutex_unlock(&m->mutex);
    if(overflow) {lintel_vgpu_quarantine(g);return -EOVERFLOW;}
    for(unsigned i=0;i<count;i++)
        (void)lintel_vgpu_signal_device_fence(g,events[i].ctx,events[i].ring,events[i].cookie);
    lintel_vgpu_poll(g);
    return (int)count;
}
void lintel_fence_mailbox_destroy(LintelFenceMailbox *m) {
    if(!m) return;
    pthread_mutex_destroy(&m->mutex);free(m);
}
