# Lintel Windows Converter EXE (local, experimental)

Runs on a full Windows 10/11 PC with administrator access, Python 3.11+ and
built-in DISM/Storage tools. No GitHub login, token, cloud job or upload is used.
The EXE is unsigned. Do not disable antivirus or enterprise policies to run it.

Run LintelWindowsConverter.exe, accept administrator elevation, select your
Windows 11 ARM64 ISO, choose a local NTFS/ReFS working folder with at least 40 GB
free AFTER downloading the ISO, and type CONVERT. Use an ASCII-only working
path and unmount the ISO first if it is already mounted. It creates its own temporary
64 GB VHDX, applies Windows, prepares ARM64 UEFI boot files, and writes
windows11.hvsparse and SHA256SUMS in a timestamped folder under Downloads\LINTEL.
A working copy and logs remain in the chosen working folder. The Downloads drive
needs enough additional space for the finished copy.
The ISO is preserved. Existing output is not overwritten. The EXE does not
format a selected host physical disk. Keep the PC awake/running until finished.

Copy the .hvsparse to your iPad and import it into Lintel. Keep existing code.fd
and vars.fd. This EXE only prepares the disk; it does not include firmware,
Windows media, activation, keys, or a preconfigured administrator account.
Use official Windows ARM64 media and your own license. Split WIM unsupported.
Your provider must allow mounting/offlining virtual disks. No nested VM needed.
If cleanup cannot safely detach a virtual disk, temporary files are retained and
the warning shows their location; investigate and detach it before removal.

Validation: executable self-test verifies embedded payload SHA-256 and safe
extraction; PowerShell syntax is parsed without disk operations; actual packer
fixtures round-trip and verify no-overwrite; structural tests check key safeguards. A successful build is NOT proof of
real Windows ISO conversion or guest boot. Those remain UNVERIFIED. If it fails,
send the exact error or conversion.log, with personal paths redacted if desired.

GPL-2.0-or-later. Source and license included in the source ZIP and public repo.
The payload is extracted into a unique temporary folder, removed after exit.
Prepared output/logs remain in the chosen folder. Execution policy is changed
only for the child PowerShell process, not persistently. No network code is
invoked in the local-ISO route. Python is discovered via py -3 or PATH.

Build on Windows: python pc-converter/prepare.py; compile generated
pc-converter/build/Launcher.cs using .NET Framework csc.exe with app.manifest,
System.Windows.Forms.dll, System.IO.Compression.dll,
System.IO.Compression.FileSystem.dll and embedded resource payload.zip.
See .github/workflows/build-pc-converter.yml for the complete command.
