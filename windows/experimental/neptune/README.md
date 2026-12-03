# Experimental Neptune / DirectX 11 bridge

**Not connected to Lintel or Windows; no working GPU acceleration yet.**
This is a host-side experiment toward Windows DirectX 11 on iOS using the
Neptune-enabled virglrenderer and DXMT. It queries Neptune capset 7, creates
and destroys contexts, and submits privately copied/aligned command buffers via
virglrenderer. The supplied tests use a mock renderer, not a GPU. Accepted
commands are not GPU-completion fences.

The optional `virgl_bind.c` directly binds the bridge to the upstream
virglrenderer API; the caller must first initialize a working Neptune-enabled
renderer. No acceleration, capabilities, or controls should be advertised to a
VM until the entire path and asynchronous completion are validated.

Still required: cross-compiled signed iOS renderer, ANGLE/Metal, DXMT and
runtime initialization; virtio GPU PCI queues, 3D/blob/shared-memory handling,
context resource attach/detach, proper asynchronous fences and resets, native
Metal texture presentation, matching Windows ARM64 graphics driver, and
real-device integration tests. Start with a disposable copy of the guest disk.

## Tests

```sh
cc -std=c11 -Wall -Wextra -Werror neptune_bridge.c test_neptune.c -o test_neptune
./test_neptune
```

`virgl_bind.c` needs the headers and generated version header of the compatible
UTM virglrenderer fork. Compile-only ABI verification is not a runtime test.
References: https://github.com/utmapp/virglrenderer/tree/macos-next and
https://blog.getutm.app/2026/introducing-triton-directx-11-driver-for-qemu.
