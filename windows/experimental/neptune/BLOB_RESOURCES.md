# Experimental Neptune blob resource ownership

Prerequisite only. This standalone POSIX C module is NOT registered with the
VirtIO packet frontend, not linked into production, and advertises no 3D or blob
feature. Mock success and CPU-ring retirement do not prove GPU execution.

## Public integration API

`blob_resources.h` has no virgl dependency. `nb_open` copies a mockable `NbApi`
and `NbMemory`. Optional `nb_open_virgl` in `blob_virgl.c` binds the actual public
virgl API; no dlsym guesses, private exports, or ABI layout casts are used.
The create adapter explicitly populates every field in
`virgl_renderer_resource_create_blob_args`, including ctx_id, iovecs and num_iovs.
Reference: utmapp/virglrenderer macos-next commit
`dd0652b13e589c4c124ea79123a3adcd85173f4f`, `src/virglrenderer.h`.

1. Initialize the actual Neptune renderer elsewhere. Reserve exclusive renderer
   context/resource ID namespaces for this store; IDs must be 1..INT_MAX because
   public context attach/detach take signed ints. Do not independently create or
   destroy these IDs through `neptune_bridge` or any other renderer client.
2. Provide guest pin/unpin and aperture install/remove callbacks. Pin validates
   the entire writable RAM range and retains a stable host mapping until unpin.
   Failed callbacks acquire/change nothing. Successful aperture removal MUST
   revoke all guest access synchronously before the renderer mapping is freed.
   Callback implementations, including protection against RAM remapping, are the
   host's responsibility. All calls are serialized on the renderer owner event
   loop, non-reentrant, including during callbacks. No arbitrary GPU threads.
3. `nb_context_create` owns a capset-7 context and returns an opaque token.
   `nb_create` takes that context token and guest spans, pins backing RAM, copies
   iovec metadata into owned storage, and returns a resource token. Guest memory
   uses exactly size bytes of backing; host-only resources accept no spans.
   GUEST_VRAM is explicitly unsupported rather than guessed.
4. `nb_attach`/`nb_detach` track bounded context-resource edges. The virgl public
   APIs are void: success means called with validated live IDs, not renderer/GPU
   acceptance. Context creation for a blob does not imply automatic attachment.
5. `nb_map` validates flags, offset/size/host-pointer alignment, aperture bounds,
   and overlap before exposing memory. It returns only cache info, not a raw
   pointer. `nb_unmap` revokes guest aperture access before renderer unmap.
6. Quiesce outstanding guest work using real backend-specific synchronization
   before unref/destroy/reset. `nb_unref` unmaps, detaches, calls renderer unref,
   THEN releases guest leases and owned iovecs. `nb_context_destroy` unrefs its
   creator-owned blobs (also detaching other contexts), detaches foreign blobs,
   then destroys the context. It does not destroy foreign resources.
7. `nb_reset`/`nb_close` can fail and must be retried. On failure DO NOT reset the
   renderer, free guest RAM, tear down aperture callbacks or discard the store.
   Partial cleanup is allowed, but failed objects retain ownership. A failed
   aperture install followed by failed renderer-unmap quarantines the mapping;
   it reserves its aperture interval, rejects another map, and can be cleaned
   with unmap/unref/reset. No unref or unpin occurs through an active mapping.

Tokens share a non-recycling 64-bit serial within a store, including across
reset, so recycled guest IDs and wrong-kind tokens cannot refer to old objects.
Serial exhaustion fails closed. Tokens are store-scoped and MUST NOT survive
successful close or be used with a different store. Output parameters are only
written on success. Errors are negative errno for module validation and backend
errors of either sign unchanged. Store open requires `NbStore *s = NULL`.

## Limits and failure semantics

64 resources, 32 contexts, 256 iovecs/resource, 64 MiB/resource and 128 MiB/store.
These are independent of the existing resource2d budget: eventual frontend
integration MUST provide a shared aggregate admission budget, or avoid enabling
both independent pools. This module alone does not enforce a combined 2D+blob
budget. Guest spans reject zero length, sum/size mismatch, address overflow,
invalid callback mappings and pointer overflow. Unknown memory/flag/cache modes
are rejected conservatively; mappable/shareable/cross-device values match the
pinned public header. Cross-device requires shareable.

The host must prevent ID collisions with other renderer users, command access
to destroyed resources, asynchronous teardown, and guest writes racing renderer
consumption. This module does not sandbox renderer commands or synchronize GPU
reads. Explicit detach/unref semantics do not imply GPU completion.

## Executable mock regression suite

From this directory run `sh test_blob_resources.sh` (strict C11, warnings as
errors). `SANITIZE=1 sh test_blob_resources.sh` also runs UBSan and ASan/leak
checks. `VIRGL_INCLUDE=/path/to/configured/virgl/include` additionally compiles
and executes the SAME suite through the optional public adapter, with mock
public symbols checked against the real header and compile-time constant checks.
No renderer library or actual GPU is needed for these mock tests.

Tests cover retained/copied metadata, rollback of partial pin/create/map,
cleanup retry after remove/unmap failure, unmap/detach/unref/unpin ordering,
context ownership and foreign attachments, stale/reused IDs, invalid signed IDs,
cache validation, map overlap/adjacency/alignment/overflow, exhausted context and
resource slots, and budget recovery. Allocation failure is handled in code but
is not fault-injected. No hardware rendering is tested.

## Explicit remaining gaps

The existing bridge and this module are separate owners. A future unified
frontend must choose one context owner and wire submit/fence handling, packet
resource commands, guest RAM leases, shared 2D/blob budgets and aperture mappings
through it before advertising any capability. Renderer/iOS port, Windows ARM64
guest driver, cross-process/native resource sharing, board registration, real
guest draw and host capture remain prerequisites. There is no iPhone or Windows
guest GPU available here and no end-to-end acceleration claim.

## Guest-window adapter

`../vgpu/blob_window.c` now connects this store's aperture callbacks to the bounded `LintelGpuAperture` implementation. It provides transactional map installation and generation-checked revocation, while forwarding explicit writable-RAM pin/unpin callbacks supplied by the VM owner. A failed renderer unmap leaves the store/token/leases owned for retry, but the CPU aperture is already inaccessible. Neither the window nor the RAM provider may be destroyed/reset until `nb_close` succeeds.

Sixteen additional integration cases exercise the **actual store and window code together** with a mock renderer: mapped reads/writes, overlap rejection, attach/detach, revocation before backend unmap, quarantine/retry, stale resource tokens, read-only RAM rejection, retained iovec lifetime and failed-close recovery. They run in `../vgpu/run_tests.sh` and its UBSan CI job. The native iPhone job compiles the store, window and public adapter against real engine and pinned virgl headers. The generated `virgl-version.h` is only an empty version include for compile checks; the API structures/prototypes/constants come from the actual pinned public header.

This still does not attach the store to guest packet dispatch or unify its context ownership with `neptune_bridge`. Integration must first establish real renderer quiescence and failure-aware reset ordering; freeing mapped resources simply because a CPU-ring fence retired is unsafe. No production board registration, host RAM pin implementation, PCI memory BAR, 3D feature negotiation, Windows driver installation or hardware draw is added by this adapter.


## Unified controller follow-up

The separate-owner limitation above is now addressed for a **standalone,
exclusive blob-only controller** by `../vgpu/device_control.c`: NbStore owns
native contexts and the bridge explicitly borrows them. See
`../vgpu/DEVICE_CONTROL.md` for the mandatory real CPU/GPU quiescence callback,
retryable error-returning lifecycle, resource namespace contract, wire layouts
and integrated tests. This does not bind resources to the production transport
or supply actual backend quiescence. The old void VirtIO reset remains unsuitable
for resource cleanup; no new feature is advertised.
