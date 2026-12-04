# Guest 3D acceleration: feasibility and implementation plan

Status: **early implementation — guest GPU acceleration is not implemented end-to-end or verified.** This document describes a candidate path, not a feature announcement. Baseline: `986346ba7c425873f9c83793acff55a28a454ae6` (the active `windows/` runtime).

## What exists today

`windows/devices/fb_display.c` exposes a RAM framebuffer through fw_cfg; `windows/devices/fb_metal.m` uploads the resulting pixels and draws a textured quad using Metal. The GPU can therefore help **present** an already-rendered image. That does not let Windows submit 3D work to the Apple GPU. `windows/devices/winvirt.c` does not instantiate a guest GPU; `windows/devices/virtio.h` supplies a general modern PCI virtio transport, not a virtio-gpu device or 3D renderer. The separate root `devices/pvg*` is legacy and is not linked into the Windows runtime; it is not a drop-in Windows 3D driver.

The project README records successful native compilation, but Windows boot, JIT execution, and physical-device operation are not yet verified. Those checks must precede any claim about guest graphics.

## Candidate: virtio-gpu + Windows WDDM + Metal

UTM's [Triton/Neptune write-up](https://blog.getutm.app/2026/introducing-triton-directx-11-driver-for-qemu) reports Direct3D 11 in Windows ARM64 on QEMU/macOS using a virtio GPU, a guest WDDM driver, and a host renderer. Its [driver build project](https://github.com/utmapp/build-viogpu3d) describes ARM64/ARM64X Windows packages containing a kernel driver and Neptune user-mode driver. The earlier article described an iOS port as future work, but the later [UTM 5.0.8 release notes](https://github.com/utmapp/UTM/releases/tag/v5.0.8) report DirectX 11 on iOS with DXMT. That is strong evidence the architecture can work on iOS, **not evidence it works in Lintel**: UTM uses QEMU while Lintel uses a different VM engine.

A candidate data path to evaluate is:

```text
Windows ARM64 D3D11 application / DWM
  -> compatible WDDM kernel + user-mode driver
  -> virtio-gpu PCI device / command queues in Lintel
  -> compatible Neptune-capable host renderer
  -> iOS-compatible D3D11-to-Metal backend
  -> Metal texture / synchronized scanout -> CAMetalLayer
```

The upstream macOS demonstration uses QEMU and components that Lintel does not have. Lintel cannot enable it by turning on Metal or copying a driver. Backend iOS compilation, feature support, shader translation, dependency licensing, app signing and device compatibility all remain open. Do not assume that a macOS binary, helper process, private API or Apple Game Porting Toolkit component can be shipped on iOS. UTM reports an iOS DXMT route; integrating its dependencies and protocols into Lintel remains unverified. If it cannot meet platform, licensing or runtime requirements, stop and evaluate another backend rather than advertising acceleration.

## Implemented so far

`windows/devices/gpu_3d_protocol.c` parses a bounded subset of virtio-gpu 3D commands (capability discovery, context create/destroy and command submission) through a backend interface. `gpu_3d_virgl.c` maps those calls to virglrenderer when explicitly compiled with its SDK; otherwise it is disabled. Portable tests use a fake renderer only. The parser is **not connected to a guest PCI device**: it does not handle resources, shared-memory blobs, scanout or asynchronous GPU fences. It rejects fenced requests and does not advertise guest 3D. A real backend, Windows driver and physical-device validation are still required.

## Staged work and exit criteria

1. **Baseline:** boot a licensed Windows ARM64 image on an actual supported iPhone/iPad with JIT; record device, iOS, commit, driver state and successful framebuffer/input. Keep current RAM framebuffer as a fallback and do not alter existing disks. No baseline has been established by this document.
2. **Dependency spike:** identify mutually compatible, pinned guest-driver, host-renderer and translation-backend revisions; check GPL and all transitive licenses, redistribution, signing and iOS API constraints. Cross-build a minimal offline Metal triangle on iOS using the proposed backend; verify shader compilation and command submission on device. A triangle proves only host capability, not guest 3D.
3. **Device protocol:** implement a separately gated modern virtio-gpu PCI device, conforming to the selected driver/renderer protocol (control and cursor queues, capability sets, resources, context lifecycle, and fence completion as required). Audit existing virtqueue behavior against the chosen driver before relying on it. Do not advertise unimplemented features or a 3D capset. Test invalid guest addresses, malformed descriptors, queue reset, large allocations and resource exhaustion with bounded memory and no host crashes.
4. **Guest driver:** build or obtain an appropriately signed matching ARM64 driver package and install it in a disposable, backed-up guest. Include ARM64X/x86 user-mode components when testing emulated x64/x86 apps. Test-signing and trusting a test certificate weaken guest security; use only a disposable development VM, disclose the trade-off, and do not change the user's image or security policy automatically.
5. **Renderer integration:** connect validated guest commands to an iOS-compatible in-process renderer. Implement resource lifetime, synchronization, GPU-completion fences and scanout handoff without assuming QEMU's process isolation is available. Treat all guest commands as untrusted; bound queues, resources and shader compilation, and handle failures without damaging the guest disk. Keep acceleration experimental and off by default until verified.
6. **Proof:** show a known D3D11 triangle rendered by a native ARM64 Windows guest application through the WDDM adapter to the actual Apple GPU, with matching output/readback, adapter details, logs and a captured GPU trace or equivalent host evidence. Exclude Microsoft Basic Render Driver/WARP and merely showing a Metal-composited RAM framebuffer. Repeat with desktop composition, resizing, guest shutdown, app background/resume, low memory and malformed submissions. Record guest/host versions, exact revisions, driver signatures, feature levels, limitations and reproduction steps.
7. **Regression/release:** run existing portable checks plus Apple SDK builds, hardware tests and security review. Confirm a missing/failed renderer falls back safely to the existing framebuffer, without falsely reporting 3D support. Only expose a user-facing setting after the above works; publish precise supported APIs and devices, and do not claim D3D12, Vulkan, game compatibility or performance without separate evidence.

## Unresolved decisions

- Which exact Neptune/virtio-gpu features and synchronization semantics the selected driver requires, and whether the existing transport supports them.
- Whether compatible renderer and shader-translation dependencies can actually build and run in-process on iOS, including shared resources and GPU fences.
- Driver signing/distribution, source and binary license compatibility, and maintenance of pinned forks.
- GPU resource budgets and failure isolation given iOS memory limits and the lack of a separate renderer process.

Until these are answered and the device proof succeeds, 3D acceleration is **unconfirmed and unavailable** in Lintel.
