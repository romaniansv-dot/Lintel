# Graphics in Lintel: what is accelerated

## Scope

Lintel uses the iPhone/iPad's actual default Metal device for **host framebuffer presentation**. Its device name is displayed in the app. This is not GPU passthrough, an accelerated Windows display adapter, or a Direct3D implementation. Windows still renders through the RAMFB/BasicDisplay software-framebuffer path. An Apple GPU will not appear as a usable Windows GPU in Device Manager because of these changes.

The repository already had a Metal presenter. This change replaces its upload/lifetime and change-detection implementation; it does not claim to introduce Windows 3D acceleration or a previously absent Metal backend. There are no measured performance or compatibility claims.

## Implemented host pipeline

1. Validate the RAMFB configuration before exposing guest memory: XR24/AR24 only, four bytes per pixel, bounded dimensions/stride, overflow-safe address range, and the complete padded last row mapped into RAM.
2. Copy visible guest rows into a presenter-owned shared Metal staging buffer. Never wrap guest RAM in a zero-copy buffer: its ownership, alignment, mappings, and asynchronous writes do not satisfy such a contract.
3. Compare every visible byte against the last snapshot. The old sampled hash could miss cursor, text, and isolated-pixel updates. Source-row padding is not screen content.
4. Blit only the bounding span of changed rows into a **GPU-private BGRA texture**. Scaling, sampling, and composition onto the drawable run in a Metal render pass. The current implementation is row-span damage, not tiled damage.
5. Keep at most three staging slots in flight. A slot is not reused until its command completion handler releases it. All texture writes occur as ordered commands on one Metal command queue, not CPU texture mutations racing a previous draw.
6. Skip a poll rather than grow an unbounded GPU queue. Retry a full upload after aborted submission or GPU failure. A new texture or target layer also receives a complete upload. Drawable resize triggers redraw even if guest pixels did not change.
7. Configure the layer on the main thread. The short layer-reference lock is not held during pixel copying, drawable acquisition, or GPU execution.

The timer polls at 60 Hz. That is neither a guaranteed guest frame rate nor proof that frames are visible on the panel. Unchanged frames are not submitted. A full byte scan costs CPU/memory bandwidth, so benchmark power and throughput on device before calling this faster overall. A future guest dirty-page/fence protocol could avoid polling/copying unchanged data.

### Resource bounds

The accepted guest RAMFB dimensions remain 64–8192 on each axis, with stride at most 65536. Presentation separately caps an aligned staging allocation at 64 MiB per frame. 3840 × 2160 BGRA fits that budget, but this **does not add that mode to firmware or Windows**. Texture allocation can still fail on memory-constrained devices. The presenter exposes a resource-limit status instead of treating allocation failure as a successful frame.

Staging slots are allocated lazily. Worst-case presentation memory includes three staging buffers, the CPU comparison snapshot, and the private texture, in addition to system drawables and Windows RAM. The per-frame limit is not a total process-memory guarantee. Old-mode resources are released only after their in-flight commands finish and before new-mode resources are allocated.

## Diagnostics

The app shows:

- The actual default Metal device name.
- Renderer initialization, command-completed activity, resource limits, or command errors.
- Cumulative submitted commands, successfully GPU-completed commands, polls skipped because all staging slots are busy, visible upload bytes submitted, and GPU failures.

`hv_fb_metal_frames` now reports **GPU-completed commands**, rather than commands merely queued by the CPU. Neither count is a panel-presented-frame measurement. “Active” means at least one command completed; it does not certify Windows boot, current screen visibility, or an accelerated Windows driver.

## What full Windows 3D acceleration still requires

A separate, substantial implementation is needed:

- A guest-visible virtual GPU with a documented, validated command/resource protocol, reset semantics, fences, interrupts, and display/memory integration with this emulator.
- A compatible Windows ARM64 WDDM kernel display driver and user-mode graphics driver. A framebuffer/indirect display driver alone does not accelerate arbitrary Direct3D workloads. A Linux virtio/virgl driver is not a Windows solution.
- A host graphics backend translating supported guest graphics commands/shaders to Metal, or to a suitably licensed and supported intermediate implementation. Merely adding MoltenVK/DXVK libraries does not connect Windows guest commands to the host GPU.
- Strict guest-command validation, handle/resource isolation, bounds checks, synchronization, memory budgets, device removal/recovery, and a security review.
- Driver distribution/signing, supported Windows versions, Direct3D feature-level conformance, and device testing.

The iOS graphics API does not expose general Apple-GPU passthrough to this userspace emulator. There is intentionally no “Enable Direct3D” switch that silently leaves software rendering in place.

## Validation

### Portable tests

```sh
python3 windows/tests/test_graphics.py -v
```

These compile and execute the **actual** C RAMFB callback and damage helper. Only guest physical-memory lookup and fw_cfg registration are stubbed. Tests cover formats, strides, bounds, address wrap, padded mappings, malformed configuration preserving the current scanout, single-pixel damage missed by sampling, odd widths, last-row changes, static frames, padding, forced retry, and staging ownership. They do not execute Metal or emulate a Windows GPU.

The main `make test` includes this suite. The `metal-compile` GitHub Actions job compiles the actual Objective-C presenter for ARM64 iOS with the Apple SDK; a successful compile is not a GPU execution test. Existing Swift parsing continues to run. The full app still needs its normal Xcode compile/link check.

### Device acceptance checklist (not yet performed for this change)

- Install a signed app on a supported physical iPhone/iPad, enable JIT, and boot a licensed Windows ARM64 disk.
- Confirm the reported Metal device matches the host and completed-command counters increase only after successful GPU commands.
- Enable Metal API Validation and inspect an Xcode GPU capture: blit encoder followed by draw, correct resource hazards, no shared staging slot reused before completion.
- Exercise static desktop, blinking caret, one-pixel patterns, rapid scrolling, video, and full-screen transitions; no updates should disappear due to sampled hashes.
- Change guest modes supported by the installed firmware, rotate, dismiss/reopen the session, and attach/detach the canvas while work is in flight.
- Induce drawable starvation, allocation failure/low memory, and a GPU error; check bounded memory, no UI-lock deadlock, and a full resynchronization upload.
- Compare CPU time, upload bandwidth, GPU time, power, thermals, and input latency against the old presenter at matching guest/display dimensions. No speed-up is asserted until measured.
- Inspect the graphics card at phone/iPad widths, large Dynamic Type, and light/dark mode. Native visual QA has not been performed in the Linux editing environment.

Snapshot copying does not introduce a guest vblank fence. The guest can change its framebuffer during the CPU copy, so tearing remains possible. Full virtual-GPU acceleration, driver work, selectable guest resolutions, and the broader UI redesign are outside this host-presentation patch.
