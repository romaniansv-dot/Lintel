# Automatic ISO import — Lintel 0.4

## Download and use

Unsigned Lintel 0.4 IPA: https://github.com/romaniansv-dot/Lintel/actions/runs/46499772140/artifacts/15419555224

Sign/sideload with compatible get-task-allow signing. Open Manage machine files → Import Windows ISO or prepared disk and select ONE Windows 11 ARM64 .iso. Selecting an ISO opens the conversion assistant, not the prepared-disk copier. Alternatively choose Get or prepare a Windows disk → Import an ISO and convert automatically.

Conversion is CLOUD-BASED, not an on-device/offline ISO converter. It requires a PRIVATE copy of the current source with remake/windows-first, build-henge.yml registered on its default branch, the new iso-engine.yml workflow, sufficient runner storage and Actions allowance. The public Lintel repository is deliberately rejected. A fork of a public repository cannot simply be made private; create an independent private source copy instead. Enter the private owner/repository and a fine-grained token scoped to that repository with Contents read/write and Actions read/write. Never paste that token into chat.

## Pipeline

1. Explicitly confirm uploading ISO/media and using GitHub Actions. The confirmation also covers downloading only missing firmware from the pinned QEMU source.
2. Validate local regular-file/size/ISO-UDF signature, hash on a utility task, and stream 64 MiB upload pieces. Original ISO is not overwritten. No whole-ISO RAM buffer.
3. Upload parts and their manifest to a private release. Readers of that repository can access these files. The token goes only to GitHub API/upload hosts and remains in operation memory; cross-host asset redirects strip Authorization.
4. Reconstruct and SHA-256 verify the ISO on a private Windows runner. The runner checks for ARM64 WIM/ESD media, creates a new isolated 64 GB virtual disk, applies Windows, prepares UEFI boot files, and packages a single windows11.hvsparse transport. Split-WIM media is not supported. It does not rename an ISO or call an empty disk installed Windows.
5. Publish bounded disk parts and a final manifest to the same private release. Delete ISO upload parts after a complete disk result exists.
6. Automatically download and verify every disk part and the complete disk, check device free space, and atomically import the prepared file without overwriting an existing disk.
7. Install only missing firmware using the existing pinned/checksummed download path. Existing code.fd/vars.fd are preserved. After successful device import delete the private transfer release. JIT remains a separate device permission.

No ZIP extraction, manually hosting the ISO, or manually calculating the ISO checksum is needed for this route. Windows license, activation and Microsoft first-run setup remain the user's responsibility.

## Limits, cancellation and recovery

ISO size: 64 MiB–16 GiB. Only Windows ARM64 media is supported; the on-device signature check does NOT determine CPU architecture, the Windows runner does. Device imports may need many GB plus space for the guest's 64 GB logical disk when unpacking. The runner requires at least 40 GB free AFTER reconstructing the ISO; a standard hosted runner may be too small. GitHub plan/minutes/storage/transfer limits apply.

Keep Lintel open for upload/download. Local cancellation cleans device staging, not dispatched cloud jobs. Use the run link to manage/cancel those jobs. After a completed ISO upload, Resume conversion / download can reattach using saved repository/tag/hash metadata and a newly entered token. No credential is saved. Partial downloads restart from the beginning; partial ISO uploads must be deleted and restarted. Starting another conversion replaces the single pending recovery record: delete old transfer files first.

Private RELEASE assets do not have the three-day Actions-artifact expiration used by the older URL route. Failed/cancelled transfers can persist indefinitely. Use Manage/delete private transfer files in the assistant or the repository Releases page to remove them. Successful cleanup deletes the release but may leave its non-sensitive lightweight Git tag. Readers of the private repository can access ISO/disk parts while they exist.

Existing installed disks are not overwritten. If a disk was already imported but firmware or cleanup failed, use the ordinary firmware setup and the private release cleanup link rather than converting again.

## Validation receipt

Built source: 74a32b099b2aa18eac543cfff353030fe3e04aa1

App: 0.4.0, build 4. Native Xcode 26.6/iPhoneOS SDK 26.5 compile/link and unsigned IPA ZIP verification succeeded:
https://github.com/romaniansv-dot/Lintel/actions/runs/46499772140

IPA SHA-256: 25c600bdd512ed40e818191133246c6529981b49461680141d4e035fc18c766c

Checks succeeded: https://github.com/romaniansv-dot/Lintel/actions/runs/46499776748

- Portable regressions including 13 new relay manifest/path/order/hash/redirect/partial-cleanup/no-overwrite tests.
- Actual Swift ISO signature/hash/chunk/reassembly/checksum/manifest/cancellation tests.
- Existing actual Swift machine importer behavior checks.
- Swift parsing, Xcode project generation, and Windows preparation PowerShell syntax without executing disk operations.

No real Windows ISO was uploaded, provisioned or booted during development. End-to-end cloud conversion, device UI/background behavior, Windows boot and speed remain UNVERIFIED. A successful native build and synthetic tests are not a claim that those operations were tested. The one-time integration writer was removed. Main is unchanged; PR remains draft.
