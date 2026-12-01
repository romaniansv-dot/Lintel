#!/usr/bin/env python3
"""Adapt shared transport code. Does NOT implement local Windows provisioning."""
from pathlib import Path
import shutil
root=Path(__file__).resolve().parents[2]
shared=root/'windows/ios/Sources'
out=root/'converter/Generated'
if out.exists(): shutil.rmtree(out)
out.mkdir(parents=True)
def replace_one(text,before,after):
    if text.count(before)!=1: raise RuntimeError('Shared code changed; adapter needs review: '+before)
    return text.replace(before,after,1)
for name in ['ISOFileWork.swift','MachineFiles.swift']:
    shutil.copyfile(shared/name,out/name)
iso=(shared/'ISOImport.swift').read_text()
if iso.count('VMViewModel')!=2: raise RuntimeError('Unexpected session dependencies')
iso=iso.replace('VMViewModel','ConverterSession')
iso=replace_one(iso,'vm.syncFromBridge()','vm.transferFinished()')
iso=replace_one(iso,'Windows disk and firmware are ready for launch checks. Enable JIT if needed, then launch. Actual Windows boot and activation are not verified.','Disk and firmware are ready to export. Tap Done, then Share or Save to Files. Windows preparation and boot have not been verified end-to-end.')
iso=iso.replace('JIT remains a separate device permission.','This converter does not need JIT; the emulator requires it separately.')
iso=iso.replace('Keep Lintel open during uploads/downloads.','Keep this converter open during uploads/downloads.')
(out/'ISOImport.swift').write_text(iso)
runtime=(shared/'RuntimeDownloads.swift').read_text()
runtime=replace_one(runtime,'guard !isBusy, !WinIOSBridge.shared.isVMRunning, !WinIOSBridge.shared.isUnpacking else {','guard !isBusy else {')
if 'WinIOSBridge' in runtime: raise RuntimeError('Unexpected emulator dependency')
(out/'RuntimeDownloads.swift').write_text(runtime)
for name in ['lintel_downloads.h','lintel_downloads.c']:
    shutil.copyfile(shared/'Native'/name,out/name)
(out/'Converter-Bridging-Header.h').write_text('#include "lintel_downloads.h"\n')
resources=root/'converter/Resources'
resources.mkdir(exist_ok=True)
for name in ['runtime-downloads.json','EDK2-LICENSES.txt']:
    shutil.copyfile(shared/'Resources'/name,resources/name)
shutil.copyfile(root/'LICENSE',resources/'LICENSE.txt')
print('Prepared standalone cloud-backed converter. No VM, JIT, guest runtime or local provisioning engine.')
