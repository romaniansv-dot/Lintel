# Experimental Neptune / DirectX 11 bridge

**Not connected to Lintel or Windows; no working GPU acceleration yet.**
This is a host-side experiment toward Windows DirectX 11 on iOS using the
Neptune-enabled virglrenderer and DXMT. It queries Neptune capset 7, creates
and destroys contexts, and submits privately copied/aligned command buffers via
virglrenderer. The supplied tests use a mock renderer, not a GPU. Accepted
commands are not GPU-completion fences. The fenced path now tracks actual renderer
fence notifications, but that is not by itself proof of a hardware GPU draw.

The optional `virgl_bind.c` directly binds the bridge to the upstream
virglrenderer API; the caller must first initialize a working Neptune-enabled
renderer. No acceleration, capabilities, or controls should be advertised to a
VM until the entire path and asynchronous completion are validated.

Still required: cross-compiled signed iOS renderer, ANGLE/Metal, DXMT and
runtime initialization; virtio GPU PCI queues, 3D/blob/shared-memory handling,
context resource attach/detach, end-to-end virtqueue/reset integration for the fence tracker, native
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


## Renderer fence tracking (implemented, not wired to a guest)

`lintel_neptune_submit_fenced` reserves one of 128 completion slots, submits the
private command copy, and requests a non-mergeable per-context renderer fence.
Submission returns pending/accepted; the frontend must not complete a guest
request at that point. Its serialized renderer callback must forward
`write_context_fence` to `lintel_neptune_signal_fence`, then consume terminal
results through `lintel_neptune_take_completion`.

Context, ring, and a monotonically increasing host cookie must all match.
Late/duplicate callbacks cannot complete another context or a recreated context.
The cookie counter survives close/open and cannot wrap. Context destruction
cancels waiting results. Close discards all requests, as part of a frontend
reset; the frontend must invalidate/reset its guest queues too. A fence error
after accepted submission poisons that context and returns
`LINTEL_NEPTUNE_ACCEPTED_UNFENCED`: do not retry the command and accidentally
execute it twice. Destroy/recreate the context for recovery. An unconsumed
terminal result still occupies a completion slot, enforcing backpressure.

All entry points AND renderer callback forwarding must run on one serialized
host event loop. If a renderer callback runs on a worker thread, enqueue the
context/ring/cookie tuple onto that loop; do not access this tracker from that
thread. This tracker is not an arbitrary-thread-safe renderer wrapper.

**Important:** a renderer fence reports retirement of its selected timeline.
Neptune ring 0 and other CPU timelines can retire without GPU execution. A
`COMPLETED` result is not necessarily proof that a hardware GPU finished a 3D
workload. Preserve the guest's correct ring semantics and validate the actual
GPU timeline with a host capture. The upstream renderer also has its own
error/recovery behavior; this bridge cannot certify it.

Run the original bridge tests plus the fence regressions:

```sh
cc -std=c11 -Wall -Wextra -Werror neptune_bridge.c test_neptune.c -o test_neptune
./test_neptune
cc -std=c11 -Wall -Wextra -Werror neptune_bridge.c test_fences.c -o test_fences
./test_fences
```

These use a mock backend to exercise protocol/lifetime behavior. They do not
initialize virglrenderer, DXMT, Metal, or a Windows driver. CI additionally
checks `virgl_bind.c` against the pinned real renderer public headers.

## Windows-side 3D acceptance probe

The Windows workflow builds `d3d11-probe.exe` for native ARM64 and x64; it does
not run a Windows ARM64 VM or validate acceleration. Run the ARM64 artifact
**inside a disposable Lintel Windows guest** after a matching virtual GPU,
renderer, and signed ARM64 driver have been integrated:

```powershell
.\d3d11-probe.exe --expect-vendor 0x1af4
$LASTEXITCODE
```

This enumerates adapters, refuses `DXGI_ADAPTER_FLAG_SOFTWARE`, requires the
requested vendor, creates a Direct3D 11 device without WARP/reference fallback,
compiles actual vertex/pixel shaders, issues a triangle draw, waits for the
query completion, and reads back the result. It verifies a red center and an
untouched blue corner. Failed device creation, timeout, device loss, or wrong
pixels are failures. Output is JSON with the adapter and HRESULT. Run without
`--expect-vendor` only for debugging another environment; that does not validate
Lintel's VirtIO route. Exit 0 means the chosen hardware-class adapter passed
this guest test, exit 1 a device/render failure, exit 2 no matching adapter,
and exit 64 invalid arguments.

**Even exit 0 is not sole proof of host GPU use.** A virtual driver can report
a hardware-class adapter while delegating rendering to software. Correlate the
probe with the active host renderer's context/resource/fence trace and an Xcode
Metal capture showing its actual shader/draw execution. A native host demo,
shader compilation, a mocked callback, a renderer capset, or Metal scaling of
a CPU-drawn framebuffer does not meet the end-to-end acceptance criterion.

## Confirmed integration blockers

- The production Lintel runtime has no connected virtual 3D GPU transport,
  blob/host-memory mapping, shared texture/resource lifecycle, or matching
  Windows ARM64 KMD/UMD installation.
- The inspected UTM Neptune renderer uses its render-server/proxy path. The
  upstream article describes a macOS configuration using helper processes;
  it explicitly calls thread-based sharing an eventual iOS-port requirement.
  This is not a drop-in iOS renderer dependency or a supported iOS build recipe.
- DXMT, ANGLE/Metal, renderer initialization, texture/fence sharing, and safe
  in-process operation need an actual iOS port, code signing, and device tests.
  Do not bundle macOS/x86 D3DMetal or claim that Rosetta works on iOS.

Reference: https://blog.getutm.app/2026/introducing-triton-directx-11-driver-for-qemu

The fence tracker and probe are concrete prerequisites, not a claim these
blockers are solved. No GPU feature is advertised to Windows by this branch.
