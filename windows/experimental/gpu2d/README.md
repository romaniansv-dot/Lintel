# Experimental VirtIO GPU 2D resource groundwork

This directory is a standalone, unconnected prototype. It is **not** a PCI
GPU, driver, renderer, or 3D acceleration. It does not change the app or
Windows and is not suitable for installation. The prototype exercises bounded host-side 2D resources, scatter/gather guest
backing, rectangular transfers, and an isolated control command dispatcher.
The dispatcher supports a subset of 2D commands, but is not wired to virtqueues
or a PCI device and does not present a screen.

Run on a C11 host:

```sh
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined gpu2d.c test_gpu2d.c -o test_gpu2d
./test_gpu2d
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined gpu2d.c control.c test_control.c -o test_control
./test_control
```

Remaining work includes the VirtIO GPU PCI/control and cursor queues, scanout
lifetime and synchronization with the Metal presenter, guest driver and reset
handling. DirectX acceleration separately requires compatible 3D contexts,
blob resources and capsets, an iOS renderer backend, a matching Windows ARM64
kernel/user driver, plus extensive real-device and Windows testing. Do not
advertise 3D capabilities until they work. Test with a disposable disk first.
