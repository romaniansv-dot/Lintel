#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import hashlib, shutil, zipfile
root=Path(__file__).resolve().parents[1]
folder=root/'pc-converter'
build=folder/'build'
payload=build/'payload'
payload.mkdir(parents=True,exist_ok=True)
source=(root/'windows/scripts/prepare_windows_cloud.ps1').read_text()
before="$output = Join-Path $env:GITHUB_WORKSPACE 'windows/build/cloud-disk'"
assert source.count(before)==1
source=source.replace(before,"if (-not $env:LINTEL_OUTPUT) { throw 'Local output folder is missing.' }\n$output = $env:LINTEL_OUTPUT")
source=source.replace('Use a larger private Windows runner; a standard hosted runner may be too small.','Free more space on the selected local output drive.')
# Use scratch storage on the selected work drive for DISM as well.
before='    & dism.exe /Apply-Image '
assert source.count(before)==1
source=source.replace(before,"    $dismScratch = Join-Path $root 'dism-scratch'\n    New-Item -ItemType Directory -Path $dismScratch | Out-Null\n    & dism.exe \"/ScratchDir:$dismScratch\" /Apply-Image ")
(payload/'prepare_windows_local.ps1').write_text(source,encoding='utf-8-sig')
shutil.copyfile(root/'windows/scripts/pack_windows_disk.py',payload/'pack_windows_disk.py')
(payload/'Convert.ps1').write_text((folder/'Convert.ps1').read_text(),encoding='utf-8-sig')
shutil.copyfile(root/'LICENSE',payload/'LICENSE')
with zipfile.ZipFile(build/'payload.zip','w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
 for p in sorted(payload.iterdir()): z.write(p,p.name)
digest=hashlib.sha256((build/'payload.zip').read_bytes()).hexdigest()
launcher=(folder/'Launcher.cs').read_text()
assert launcher.count('PAYLOAD_SHA256_PLACEHOLDER')==1
(build/'Launcher.cs').write_text(launcher.replace('PAYLOAD_SHA256_PLACEHOLDER',digest))
with zipfile.ZipFile(build/'LintelWindowsConverter-source.zip','w',compression=zipfile.ZIP_DEFLATED) as z:
 for p in sorted(folder.iterdir()):
  if p.is_file(): z.write(p,p.relative_to(root))
 for name in ['prepare_windows_cloud.ps1','pack_windows_disk.py']:
  p=root/'windows/scripts'/name;z.write(p,p.relative_to(root))
 z.write(root/'LICENSE','LICENSE')
print('Embedded payload bytes:',(build/'payload.zip').stat().st_size)
print('Payload SHA-256:',digest)
