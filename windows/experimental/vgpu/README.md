# Experimental guest virtual GPU transport

This is an experimental Windows ARM64 guest 3D path: VirtIO GPU transport,
Neptune/virglrenderer, iPhone DXMT, a shared blob aperture, and validated
BGRA/BGRX frame copy into the existing Metal display. The iOS VM startup path
enables it only after the bundled renderer/backend, ABI, controller, aperture,
and quiescence initialization succeeds. It has not been tested on a physical
iPhone/iPad or proven to render a Windows guest frame.

## Implemented

- VirtIO GPU PCI device ID `1af4:1050`, non-VGA display class, two split queues and INTx notification through the existing transport.
- Guest resource creation, guest scatter/gather backing, validated resource transfers, one scanout, flush callbacks, and 64x64 BGRA cursor update/movement/hide callbacks. These use the existing `experimental/gpu2d` implementation, preserved here from the separate `experimental/virtio-gpu-2d` branch.
- Caller-selected display dimensions up to 8192 per axis. The resource backend separately enforces a 64 MiB per-resource and 128 MiB aggregate CPU image budget. A configured preferred mode does not change firmware modes or the active app display.
- A maximum of 64 requests per queue per drain. The VM's device event loop must call `lintel_vgpu_poll` to resume a bounded drain and make renderer progress. No unbounded guest-controlled loop runs inside a notify callback.
- Owned request snapshots, readable-before-writable descriptor validation, non-overlapping response buffers, size/address overflow checks, read-only guest RAM protection, and prevalidated RAM spans before resource mutations.
- Strict descriptor parsing is opt-in for this GPU. It checks ring span/alignment, avail-index overrun, invalid/reused heads, cycles, flags, unmapped buffers and unnegotiated indirect tables. Invalid rings request `DEVICE_NEEDS_RESET` and a config interrupt rather than replacing an outstanding request.
- Enabled strict queues cannot be remapped under retained requests. Other devices keep their existing descriptor parser. The common transport adds a reset callback and overflow-safe buffer-copy bounds.

## 3D packet path

`neptune_control.c` decodes Neptune capset queries, capset-7 context creation/destruction, and bounded aligned `SUBMIT_3D` requests into the real `neptune_bridge` API. Fenced submissions retain private header metadata and a unique host request identity. A renderer timeline callback—not submission—makes a deferred response available.

The protocol-bring-up binding `lintel_vgpu_bind_neptune_for_bringup` connects this decoder to the actual VirtIO control queue. A fenced request retains a **copy** of its descriptor chain, withholds its used-ring entry, and publishes the response only after the decoder returns a matching completed or failed timeline. The guest can rewrite its original descriptors without redirecting a delayed completion. Reset cancels renderer contexts and discards retained replies before clearing ring state; old callbacks must not write to a newly configured queue.

Binding requires a ready, exclusively owned Neptune bridge with no live contexts or pending callbacks, and must happen before queue enable/driver startup. The renderer must outlive the GPU. All backend entry points and callback forwarding must run on the same serialized device event loop. GPU PCI accesses and polling share the frontend lock; callbacks must not re-enter the GPU. Never invoke bridge callbacks directly from an unrelated GPU worker thread; enqueue them onto the owner loop.

An additional `lintel_vgpu_bind_device_for_bringup` connects the unified blob
controller to the same queues, exclusively: it accepts unfenced display-mode
discovery, validates one-plane BGRA8/BGRX8 `SET_SCANOUT_BLOB`, and copies a
flushed shareable host texture into a synchronous host callback. The iOS
framebuffer adapter copies that snapshot into a lifetime-locked buffer consumed
by the existing Metal layer presenter. It rejects 2D resources/cursor use
rather than sharing resource IDs unsafely. The owner loop pauses other guest
vCPUs before servicing queues; patched Neptune suspends ring/async workers and
the DXMT hook waits for accepted GPU work before blob mapping/copy. This remains
experimental: driver/device failure propagation and real-device validation are
not complete. See `DEVICE_CONTROL.md` for the lifecycle contract.

Normal GPU creation remains 2D-only: one scanout, zero capsets, and no
VIRGL/CONTEXT_INIT/RESOURCE_BLOB advertisement. The explicit iOS bring-up path
advertises those features and Neptune capset 7 only after backend preflight,
renderer initialization, controller binding, shared aperture attachment, and
quiescence setup all succeed. If any startup check fails, 3D remains
unadvertised. Negotiation and a successful host call are not proof that the
guest driver starts or that a real GPU draw occurred.

A successful renderer timeline is still not hardware proof: Neptune CPU timelines, including ring zero, may retire without GPU execution. The hardware-only Windows Direct3D probe from the preceding branch must eventually be run inside the actual VM and correlated with a host Metal GPU capture.

## Native renderer integration (experimental)

`device_virgl.c` connects the unified controller's context, blob, submission and fence operations to the pinned virglrenderer public API. `virgl_runtime.c` can initialize the process-global renderer in Neptune thread-server mode, preflight the configured DXMT image and its directx-native ABI, bind the controller and its host-visible aperture, and shut down in ownership order. `fence_mailbox.c` queues native callbacks without re-entering the GPU lock; the owner loop pumps them and a queue overflow quarantines the device instead of fabricating completions.

The runtime now routes the controller's quiesce callbacks into patched Neptune
ring/async-worker suspension and the DXMT immediate-context GPU-idle export.
When bound, VirtIO queue notifications and resets are deferred to CPU 0's
owner-loop callback; it pauses other guest vCPUs before it locks devices or
services GPU work. Callers must provide stable guest RAM pinning and a
synchronous blob presentation callback. Before any renderer/capset call, the
caller must configure the three NPT backend library paths and NPT_BACKEND as
documented in `virgl_runtime.h`; D3D12/capset overrides are refused. A validated
library/ABI and successful initialization do not prove a D3D device or GPU
draw. Renderer callback delivery, API binding, ABI rejection, reset failure and
cleanup are tested using fake native exports and a fake DXMT library, not a
physical GPU. The experimental app build now wires startup, guest-vCPU pause,
aperture, and display copy. A separate Windows job builds a test-signed native
ARM64 WDDM/Neptune driver package; guest installation and hardware rendering
remain unverified.

## Output and lifecycle contract

Frame/cursor callbacks receive pointers valid **only until the callback returns**. They must copy/consume the pixels synchronously, must not retain resource pointers, and must not re-enter the device. The blob path suspends and drains all contexts before temporary renderer mapping; the framebuffer adapter copies BGRA/BGRX snapshots into storage protected against concurrent Metal upload/replacement. A NULL pointer blanks GPU scanout and falls back to RAMFB. This adapter is used by the experimental iOS VM startup path.

Before destroying the GPU, stop polling and guest PCI callbacks and detach its PCI slot. Do not close/reinitialize an attached renderer while the frontend still owns pending commands; reset the frontend first. Neither board registration nor a renderer startup thread is added by this patch.

## Reproducible tests

From the repository root:

```sh
sh windows/experimental/vgpu/run_tests.sh
```

The suite compiles the shared VirtIO parser, GPU resource/control implementation, PCI BAR handlers, queue frontend, Neptune bridge and 3D decoder. One Linux test also exercises actual guest instruction emulation through physical MMIO and low/high PCI windows to the GPU aperture, while mocking the MMU, GIC, JIT and native renderer. The other transport harness stubs engine RAM and PCI registration/IRQ edges. This is not a Windows guest or GPU execution test.

Current local results:

- 58 transport integration cases: scatter/gather, transfer/scanout/cursor, response safety, aggregate memory budget, ring wraparound, bounded drain, malformed rings, reset cleanup, actual queued Neptune submissions, deferred replies, retained-descriptor ownership, inline retirement, stale callbacks, outstanding-head reuse, and queue remap rejection.
- 25 Neptune packet/deferred-response cases: capsets, context validation, command lengths/flags, ticket uniqueness, backpressure, cancellation, poisoned contexts, stale callbacks, and accepted-but-unfenced failure handling.
- 3349/3350 unified controller contract checks plus framebuffer adapter tests for BGRA/BGRX copies, alpha normalization, bounds and blanking.
- Existing 2D resource and control regression executables.

GitHub Actions additionally runs UBSan and compiles the new sources for ARM64 iPhone against the **real** engine headers and Apple SDK. Passing CI is not proof of end-to-end guest graphics.

## Still required for real Windows 3D

1. Verify the exported DXMT shared texture's CPU mapping is linear and coherent
   for the WDDM-provided format, stride, and offset on physical iOS hardware.
2. Install the matching test-signed Windows ARM64 graphics driver in a
   disposable guest and verify a hardware-only D3D11 draw/readback.
3. Validate renderer disconnect/device-loss reporting, failed Metal work
   propagation, app teardown, and GPU scanout on real iPhone/iPad hardware.

Do not label this as validated or generally supported Windows 3D acceleration.
The build packages the experimental path and a matching test-signed guest
driver; no Windows guest rendering or physical GPU execution has been verified.

## Shared-memory aperture primitive

`aperture.c` provides a bounded, non-owning mapping registry for a future guest-visible GPU host-memory window. It validates page-aligned offsets, rounded reservation overlap, exact blob byte bounds, source mapping sizes, host/guest address overflow, slot exhaustion and generation exhaustion. Generation-checked removal prevents stale cleanup from removing a newer mapping of the same resource ID. Reset preserves the monotonic generation counter.

Scalar little-endian reads/writes support widths 1/2/4/8. Aligned shared command-ring words use host acquire/release atomics; unaligned accesses are bytewise, not word-atomic. Unmapped space, page padding and accesses crossing a blob's actual byte extent cannot expose adjacent host data. The owning device lock must serialize map changes and MMIO accesses, and the aperture entry must be removed before the renderer unmaps/frees its host pointer. This primitive does not take ownership or make an untrusted host pointer safe by itself.

The engine's existing exclusive-load/store model compares the previously loaded value at store time; it does not model an architectural exclusive monitor or detect a renderer write that changes a word and then changes it back (ABA). The new device compare/exchange preserves that limitation. Therefore the exclusive path is not yet a proof of full Arm LL/SC correctness for shared GPU memory and must be resolved or shown unnecessary for the actual guest driver before production enablement.

An opt-in bring-up binding adds a 64-bit host-visible PCI shared-memory BAR and capability, using the same aperture as the blob window. It does not enable the RESOURCE_BLOB feature, register the GPU on the production board, provide a scanout, or implement real renderer/GPU quiescence. Aligned 1/2/4/8-byte accesses use true host compare/exchange through guest CAS, RMW and exclusive-store emulation; 16-byte GPU atomics fail closed. Map/unmap and accesses must share the device lock. Tests cover contention with a simulated renderer thread and guest instructions through the PCI bus; they do **not** demonstrate Windows rendering or GPU completion.
