/* Test-only dynamic library: has no renderer or GPU implementation. */
#include <stdint.h>
#ifndef TEST_DXMT_ABI
#define TEST_DXMT_ABI 1u
#endif
uint32_t dxmt_native_abi_version(void) {return TEST_DXMT_ABI;}
void D3D11CreateDevice(void) {}
void CreateDXGIFactory1(void) {}
void dxmt_event_create(void) {}
void dxmt_event_close(void) {}
void dxmt_event_dup_fd(void) {}
