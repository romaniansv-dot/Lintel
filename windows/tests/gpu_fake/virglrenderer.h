/* Minimal fake ABI for the standalone adapter tests; not a renderer. */
#include <stdint.h>
void virgl_renderer_get_cap_set(uint32_t, uint32_t *, uint32_t *);
void virgl_renderer_fill_caps(uint32_t, uint32_t, void *);
int virgl_renderer_context_create_with_flags(uint32_t, uint32_t, uint32_t, const char *);
void virgl_renderer_context_destroy(uint32_t);
int virgl_renderer_submit_cmd(void *, int, int);
