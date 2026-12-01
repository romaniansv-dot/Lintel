# Lintel 0.3: guided Windows setup

The two disk rows in the previous screen were alternative formats, not two missing dependencies. A complete machine needs code.fd, vars.fd, and ONE of windows11.img or windows11.hvsparse, plus working JIT in the current process. Keep existing firmware/NVRAM; downloading it again will not install Windows.

## What changed

- Three-stage setup with readiness count and a prominent missing-disk explanation.
- A single Windows disk card instead of presenting two required disks.
- Prepared raw/packed disk import with filename normalization, streamed copying, progress and cancellation. Existing files are never overwritten; incomplete staged copies are cleaned up.
- Existing user-confirmed firmware and prepared-disk HTTPS + SHA-256 downloads remain available.
- Live JIT diagnostics and launch guards during downloads/imports.
- Free-storage, memory, power-mode, display and frame counters; shareable setup report without tokens or download URLs.
- Experimental private GitHub Actions disk preparation from the user's own Microsoft ARM64 ISO. This is NOT a bundled Windows image or an activation service.

## Get the missing Windows disk

1. Already have a prepared .img or .hvsparse? Open Manage machine files and Import files. Any supported filename is normalized. Extract ZIPs in Files first.
2. Have a prepared disk hosted somewhere? Open the download option and supply its direct HTTPS URL and SHA-256. Do not send credentials through the URL.
3. Only have Windows installation media? Use the Mac preparation guide or the experimental private GitHub option. An ISO cannot simply be renamed to .img. An empty disk is not Windows.

## Experimental private GitHub option

The destination must be a private repository containing this source and remake/windows-first branch. build-henge.yml must also exist on its default branch so GitHub registers workflow dispatch. Do not change a public repository's visibility just to use this feature; make your own private copy if needed.

Enter the private owner/repository, a direct non-expired HTTPS Microsoft ARM64 ISO URL, the ISO SHA-256 supplied by Microsoft, and a repository-scoped fine-grained token with Actions read/write and metadata read. Enter the token only into the app's secure field, never in chat. It remains in operation memory and is not saved in preferences, diagnostics or workflow inputs. The ISO URL/hash are sent to the selected private repository as workflow inputs after explicit confirmation.

The Windows runner requires at least 40 GB of free storage; standard hosted runners may be too small. Minutes/storage count toward the user's GitHub plan. Preparation applies an ARM64 WIM/ESD to a new isolated dynamic 64 GB VHDX, prepares UEFI boot files, and streams the virtual disk read-only into a checked HVSPARSE transport plus SHA256SUMS. Split-WIM media is not supported. It never selects or formats a host physical disk.

Artifacts are accessible to repository readers and expire after three days. Download the artifact ZIP while signed into GitHub, extract it in Files, and import windows11.hvsparse. Leave room for the logical guest disk when unpacking. Stopping the in-app watcher does not cancel a dispatched GitHub job; use the run page. iOS background suspension does not stop the cloud job.

## Validation boundaries

Portable packer tests roundtrip generated GPT fixtures through the real C unpacker. CI also executes the actual Swift importer tests, parses the PowerShell script without executing disk operations, and builds the full unsigned iOS app. Consult the PR build receipts for the latest results; source publication alone is not a successful native build.

No real-media cloud preparation, Windows guest boot, physical-device UI QA or speed benchmark is claimed. No Windows license, activated image, preconfigured account, signing identity or pairing file is included. File presence is not boot verification. Main remains unchanged and the PR remains draft pending device validation.
