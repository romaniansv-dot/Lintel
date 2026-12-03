# Windows ARM64 Neptune driver build

This builds the **actual Windows kernel and user-mode driver**, not just the
D3D11 triangle probe. It does not enable Lintel's experimental GPU, and it does
not establish working guest 3D. The host still needs its renderer, resource
transport, scanout and lifecycle integration before this package is useful.

## Reproducible source inputs

- [WDDM kernel driver](https://github.com/utmapp/viogpu-wddm/tree/d25bb08c4a9cfb034f4db9ea9e2982a8be02e86b)
- [Mesa Neptune UMD](https://github.com/utmapp/mesa/tree/68b837cda82b83e4778f60dc40b471b0545ea9c3)
- [Upstream build scripts](https://github.com/utmapp/build-viogpu3d/tree/51c5c4e040a1148e751ef62310533a1d9a79a315)

The `Windows ARM64 Neptune driver` workflow uses the upstream build script's
`-Target all -Arch arm64 -Os Win11 -Sign test` path on Windows 2022/VS2022/WDK.
It builds both the Neptune UMD and the Venus ICD because upstream's package
requires both files. Shipping the ICD **does not mean Lintel supports Vulkan**.

Only native ARM64 apps can use this initial package. x64-emulated apps require
the additional ARM64EC/ARM64X drivers; 32-bit apps require the x86 UMD. Do not
advertise those workloads as accelerated based on this native-only artifact.
D3D12/D3D9 support also cannot be inferred from a D3D11 host backend.

After a successful build, package validation checks actual ARM64 PE32+ machine
types, required files, INF hardware ID `PCI\VEN_1AF4&DEV_1050`, ARM64 install
sections, Neptune registration, matching INF/KMD/UMD versions, upstream source
revision stamps and test-certificate identity. Hashes and full top-level source
pins are included. Validation is **not** WHQL/attestation, a complete dependency
lock, a guarantee of host/guest protocol compatibility, or a GPU execution test.
The WDK verification-tool workarounds match upstream CI and are recorded in the
workflow; a production release needs proper independent driver validation.

## Test VM installation only, after host integration

**Do not install this certificate on a physical host, your main Windows
installation, or a production guest.** The test signing private key is public
upstream. This is a disposable development VM package, not a secure production
release. No attestation submission or Microsoft signing occurs in this workflow.
The workflow never changes any guest boot/security setting or installs a driver.

On a disposable Windows ARM64 test guest, the documented upstream procedure is:

1. Make a VM snapshot and keep access to the existing display/recovery route.
2. Enable test signing with `bcdedit /set testsigning on`. If the guest's Secure
   Boot policy rejects it, stop and choose an appropriate disposable test VM;
   this workflow does not bypass Secure Boot or silently weaken the machine.
3. Trust the supplied `VirtIOTestCert.cer` in that VM's machine Root and
   TrustedPublisher stores, then reboot:
   ```bat
   certutil -addstore Root VirtIOTestCert.cer
   certutil -addstore TrustedPublisher VirtIOTestCert.cer
   ```
4. In the package directory, run an elevated prompt:
   ```bat
   pnputil /add-driver viogpu3d.inf /install
   ```
5. Confirm the VirtIO 3D adapter actually starts, run the existing hardware-only
   D3D11 probe against vendor `0x1af4`, and capture the iPhone/iPad's Metal work.
   A successful install or a hardware-class DXGI adapter alone is not proof of
   GPU-backed rendering. Do not count WARP/software fallback as success.

The present Lintel device deliberately advertises no 3D capabilities. The
upstream KMD requires negotiated VIRGL, RESOURCE_BLOB and CONTEXT_INIT features;
installing it before host integration will not magically satisfy those checks.
Do not switch feature bits on solely to make Device Manager report success.

## Local Windows build

Check out the three pinned sources above side-by-side and follow upstream's
README. VS2022 C++ ARM64 tools, WDK, Python and Git are required. The build uses
its own Python virtual environment for Meson/Ninja. The generated package is
`build-viogpu3d/out/Win11/viogpu3d-arm64`.

Keep upstream package manifests and license notices when copying artifacts.
GitHub development artifacts expire after seven days; no binary is committed to
Lintel and no public software release is created by this experiment.
