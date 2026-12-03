# Concrete single-boot WinVM RAM owner

The iOS WinVM engine uses static process-global machine/board state. Stop asks
CPU threads to exit; it does not join them, unmap guest RAM or free the board.
Its firmware CPU reset rewrites the DTB and resets CPUs, not the RAM mappings.
The iOS bridge already forbids a second create even after a failed attempt.
The C entry point now enforces that policy atomically too, BEFORE mutating any
engine global: repeat/concurrent creates fail, including after partial failure.

`hv_winvm_pin_guest_ram` and `hv_winvm_unpin_guest_ram` have NbMemory-compatible
callback signatures. Publish-ready release/acquire orders RAM table visibility.
Pin validates the entire request in one actual writable HvRam region: ROM,
MMIO, holes, cross-region and overflowing ranges fail without acquiring a view.
Successful pointers remain valid for the PROCESS lifetime, stronger than the
individual resource lifetime. Unpin deliberately does not free that owner's RAM.
This is not a fake refcount: the actual owner never frees/remaps these mappings
and cannot be re-created through the supported C API. Directly modifying/freeing
the exposed raw machine remains unsupported.

This is ONLY a process-owned, single-boot provider, not a general HvMachine lease
pool. Any future reusable VM, remap, teardown or caller-owned preallocation
reclamation MUST replace this provider with synchronized ownership before
releasing memory. The host supplying preallocated RAM must retain it until
process exit, as the existing iOS preallocation implementation already does.

The provider is not installed into a GPU device here. The blob window can use
its callbacks, but real backend CPU/GPU quiescence, failure-aware transport/VM
reset, callback lifetime, shared aperture/atomic support and scanout still must
be integrated. Stop/CPU reset/ring0 is NOT GPU completion. Stable addresses alone
do not make GPU access safe across a guest reboot. No production 3D features are
enabled and no guest draw is claimed.

Portable tests run the exact lifetime/range helpers, including a 16-thread
one-create race and overflow/read-only/boundary cases. CI runs optimized,
AddressSanitizer and UBSan variants and compiles the actual modified WinVM C
owner against the ARM64 iPhone SDK. None of these tests execute a Windows guest
or establish Metal GPU completion.
