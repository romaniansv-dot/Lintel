# Unified experimental Neptune device controller

Experimental integration contract: an iOS VM build conditionally registers
this controller and advertises 3D only after DXMT/Neptune initialization,
aperture attachment, and quiescence setup succeed. No hardware draw or
performance claim is made. The host-visible PCI BAR is used only by that
experimental bring-up path.
`device_control.c` composes
actual `NbStore`, `LintelNeptune`, `LintelNptControl` and caller-provided memory
callbacks. An opt-in experimental transport binding now connects this controller to the
VirtIO queue frontend, without enabling production or advertising capabilities.

## Ownership and host contracts

- `lintel_device_open` owns a private store, bridge and command decoder. Both
  API tables MUST refer to the same initialized native renderer. The store alone
  creates/destroys native contexts. The bridge explicitly borrows those contexts
  through `lintel_neptune_context_borrow`; forgetting or closing a borrowed
  context never invokes the native destructor. Existing bridge-owned context
  create/destroy/close behavior is unchanged. `nb_context_create_named` preserves
  the validated guest debug name; the old unnamed store API remains supported.
- The host delegates an EXCLUSIVE renderer resource/context ID namespace to the
  controller. No parallel native renderer clients or 2D resource pool may share
  it. Unsupported commands, including RESOURCE_CREATE_2D/CREATE_3D/scanout, are
  rejected, not forwarded. This avoids independent 2D/blob ID and budget pools;
  a future mixed device MUST implement a shared namespace allocator/admission
  budget. This standalone blob-only adapter is not that mixed device.
- Every operation and forwarded renderer callback runs on ONE serialized owner
  loop. Calls are non-reentrant, including host callbacks. Requests are owned,
  immutable snapshots, not live guest RAM; request and response must not overlap.
  The store owns copied iovec/span metadata and stable pin leases. Resource and
  context wire IDs map to nonrecycling internal tokens, not raw host pointers.
- `LintelDeviceHost.suspend_context`, `drain_context`, and `resume_context`
  are mandatory, including for unfenced submissions. First suspend every live
  context, stopping CPU/worker producers until explicit resume; then drain every
  context's accepted GPU and DMA work, including failed-fence submissions.
  Waiting for one context while another can still submit against shared blobs
  is insufficient. Both suspend and drain must be idempotent for reset retry.
  Callbacks must be queued, never re-enter the controller. A Neptune CPU ring
  fence or an idle vCPU is NOT GPU proof. The iOS runtime connects suspend to
  Neptune's worker/ring gate and drain to DXMT's immediate-context wait; the
  latter still does not report failed Metal work or prove physical-device
  execution.
- Cleanup conservatively quiesces ALL live contexts before detach, unmap,
  unref, context destruction and reset (foreign context attachments are possible).
  Mapping also quiesces first because a failed map may need unmap rollback.
  Aperture revocation happens before native unmap; resources/metadata/leases are
  released before the store destroys the native context. The bridge then forgets
  its borrow, cancelling pending replies without another native destruction.
  After a successful non-reset operation, every surviving context is explicitly
  resumed before the reply. A resume failure may have partially restarted work:
  the controller blocks, retains ownership and re-quiesces all contexts on reset.
  Reset destroys contexts while stopped and does not resume them.

## Failure-aware lifecycle

`lintel_device_reset` and `lintel_device_close` return errors. Reset blocks new
requests before invoking quiescence. Missing quiescence is rejected at open;
failed quiescence releases nothing. Cleanup failure retains ownership for retry;
partial successful cleanup is legal. Failed map operations conservatively block
all subsequent requests as well, since backend rollback may have failed.

While blocked, only reset/close retry and fence callbacks are allowed; execute
returns an error and no deferred reply is published. Retain the controller,
renderer, window, aperture, RAM and pin providers. Do not reuse/free RAM, reset
the renderer or destroy native contexts independently. After successful reset,
old deferred responses are discarded, host retained queue tickets must be
invalidated, and the same controller may be reused. Fence cookies, store tokens
and decoder request serials are not recycled across reset. After successful
close, the host must never forward another callback to the freed object; use
real native quiescence and callback deregistration/lifetime synchronization.

The optional `prepare_reset` transport hook runs this controller's fallible reset
before the legacy void reset callback and queue clearing. On failure it preserves
queue ownership, asserts DEVICE_NEEDS_RESET, quarantines I/O and accepts only a
reset retry. A failed operation that blocks the controller also raises
DEVICE_NEEDS_RESET after publishing its error reply. On success the normal
frontend reset discards the held tickets before
the transport clears queue state. Bind with `lintel_vgpu_bind_device_for_bringup`,
not `lintel_vgpu_bind_neptune_for_bringup`; they are mutually exclusive. This
binding is still blob-only, uses the host-supplied quiescence callback, rejects
2D commands, and accepts only validated one-plane BGRA8/BGRX8 blob scanout.
It has no 3D capability advertisement or production device. The synchronous
frame callback can be wired to `lintel_fb_present_blob`; that helper copies
into the existing Metal framebuffer under a lifetime lock, but production
board startup does not yet bind it.
The frontend and all providers must survive failures, and after stopping PCI,
polling and callbacks, a successful guest reset and explicit unbind are required
before controller close and frontend destruction. Queue native fence callbacks
onto the owner loop; do not re-enter from a backend callback. VM teardown and
real backend quiescence remain unsolved.

## Native runtime binding

`lintel_device_open_virgl` binds both controller API tables to the same real virglrenderer namespace. `lintel_virgl_runtime_open` checks the pinned directx-native ABI and required DXMT exports, initializes Neptune in a virglrenderer build configured for in-process server and worker threads, owns a bounded callback mailbox, binds the controller and attaches the same blob-window aperture. Its patched virglrenderer hooks suspend Neptune ring/async-create producers and drain every registered D3D11 immediate context through DXMT before resuming them. In the experimental iOS startup path, GPU queue servicing is deferred to CPU 0's owner loop, which pauses other guest vCPUs before servicing the device. The caller must set the D3D11, DXGI and D3D12 paths to the same D3D11-only DXMT image before any capset query. Override variables are rejected.

Native callback wake functions must only signal the owner loop; `lintel_virgl_runtime_pump` forwards them without reentrant device locking. The mailbox and native cookie stay alive through renderer cleanup. Overflow permanently poisons that mailbox and requests reset; no successful completion is invented. Close requires stopped guest I/O and a successful reset; failed cleanup preserves the runtime for retry. The real public headers are compile-checked, but the automated lifecycle test substitutes fake renderer exports and a fake backend library. Neither initialization nor a CPU timeline is evidence of a physical GPU draw. The pinned proxy can force-retire pending fences after a server disconnect without reporting an error through this callback. Device-loss reporting and failure propagation must be implemented before these callbacks can safely represent guest-visible successful completion in production.

## Bounded wire dispatcher

Bytewise little-endian decoding, no packet structure casts. Linux UAPI
`linux/virtio_gpu.h` is independently checked in `tests/test_wire_layout.c`:

| Command | Opcode | Exact bytes |
| --- | --- | --- |
| RESOURCE_CREATE_BLOB | 0x10c | 56 + 16 * nr_entries |
| RESOURCE_MAP_BLOB | 0x208 | 40 (offset at 32) |
| RESOURCE_UNMAP_BLOB | 0x209 | 32 |
| SET_SCANOUT_BLOB | 0x10d | 96 |
| RESOURCE_FLUSH | 0x104 | 48 |
| CTX_ATTACH_RESOURCE / CTX_DETACH_RESOURCE | 0x202 / 0x203 | 32 |
| RESOURCE_UNREF | 0x102 | 32 |
| CTX_CREATE / CTX_DESTROY | 0x200 / 0x201 | 96 / 24 |
| GET_CAPSET_INFO / GET_CAPSET | 0x108 / 0x109 | 32 |
| SUBMIT_3D | 0x207 | 32 + size |

MAP_INFO response is 32 bytes, type 0x1106, cache info at 24 and zero padding.
`SET_SCANOUT_BLOB` follows Linux UAPI offsets and accepts only scanout zero,
full-frame origin, one-plane BGRA8/BGRX8, and a shareable HOST3D resource with
checked stride/offset bounds. `RESOURCE_FLUSH` validates its rectangle,
suspends every context before draining any, maps the shared blob only for the
synchronous copy callback, then resumes contexts. A copy callback failure is
reported; a failed renderer unmap blocks the device and retains ownership for
reset retry. This path does not advertise features or prove a physical draw.
Map/unmap/unref require context zero; blob create and attach/detach require a
live context. CTX_CREATE accepts only capset 7, not guessed extended flags.
Header/payload padding, flags and ring-info combinations are checked; ring info
is accepted only for fenced SUBMIT_3D. Count is bounded before length arithmetic.
The store validates resource flags, memory modes, signed renderer IDs, span
length sums/address overflow, resource/aggregate budgets, mapping intervals,
alignment, pointer ranges and leases. Invalid/truncated/trailing packets fail
before side effects; insufficient output capacity never performs a map.

Fenced SUBMIT_3D retains an opaque queue ticket until the existing bridge's exact
context/ring/nonrecycled cookie completes. Duplicate live tickets, stale callback
cookies and post-reset notifications are rejected. Fence creation failure after
acceptance yields a failed deferred response and poisons the context; commands
are not retried. Successful synchronous/unfenced operations mean accepted host
calls, not GPU execution. Native submission payloads still require backend
validation; this adapter does not sandbox Neptune commands.

## Executable evidence

`sh windows/experimental/vgpu/run_tests.sh` runs the real store/bridge/decoder/
window together against a mock native backend. The unified suite reports 2738
assertion checks, including backend create failure, copied metadata and leases,
request/flag/length/overflow rejection, duplicate IDs/tickets, deferred and
cancelled replies, fence poisoning, stale cookies after reset and ID reuse,
all-contexts-suspended-before-drain, suspend/drain failure, failed and partial multi-context resume, map rollback/unmap quarantine, cleanup retry,
quiesce-before-unref ordering, borrowed vs owned native destruction and blocked
submissions. Check counts include repeated backend-contract assertions; they
are not 2738 distinct scenarios.

Existing suites remain: 52 transport, 25 decoder, 25 aperture, 16 store/window
cases, old accepted-only bridge tests, 21 fence lifecycle cases, 189 store checks
(including stale/wrong-kind tokens). Linux UAPI compile-time size/offset/opcode
assertions independently verify wire structures. Run with CFLAGS sanitizer flags
for the transport/controller suites; `SANITIZE=1 .../test_blob_resources.sh`
runs store sanitizers. CI also compiles the new controller for ARM64 iPhone SDK
on macos-26-intel; compile success is not runtime/hardware evidence.

Remaining: an architectural exclusive-monitor strategy for guest/renderer shared
memory (the current value-based STXR approximation misses ABA writes), actual
backend CPU+GPU quiescence, production wiring of the existing
stable writable-RAM owner, VM close and native callback lifetime wiring, shared 2D/blob
namespace if mixed rendering is needed, native GPU-visible resource integration,
production board/BAR/feature negotiation, Windows ARM64 guest driver and an
actual guest draw/capture on hardware. No iPhone hardware was available.
