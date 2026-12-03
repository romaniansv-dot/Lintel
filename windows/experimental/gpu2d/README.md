# Experimental VirtIO GPU 2D resource groundwork

This directory is a standalone, unconnected prototype. It is **not** a PCI
GPU, driver, renderer, or 3D acceleration. It does not change the app or
Windows and is not suitable for installation. The prototype exercises bounded
host-side 2D resources, scatter/gather guest backing, and rectangular transfers
for the future VirtIO GPU device. Its create/attach/transfer API is not a wire
protocol implementation.

Run on a C11 host:

```sh
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined gpu2d.c test_gpu2d.c -o test_gpu2d
./test_gpu2d
```

Remaining work includes the VirtIO GPU PCI/control and cursor queues, scanout
lifetime and synchronization with the Metal presenter, guest driver and reset
handling. DirectX acceleration separately requires compatible 3D contexts,
blob resources and capsets, an iOS renderer backend, a matching Windows ARM64
kernel/user driver, plus extensive real-device and Windows testing. Do not
advertise 3D capabilities until they work. Test with a disposable disk first.
