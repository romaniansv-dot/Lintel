#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Portable structural regressions, not a substitute for Windows disk tests."""
from pathlib import Path
import importlib.util
import tempfile
import zipfile

root = Path(__file__).resolve().parents[1]
source = (root / 'windows/scripts/prepare_windows_cloud.ps1').read_text(encoding='utf-8')
payload = root / 'pc-converter/build/payload.zip'
with zipfile.ZipFile(payload) as z:
    local = z.read('prepare_windows_local.ps1').decode('utf-8-sig')
    converter = z.read('Convert.ps1').decode('utf-8-sig')
for script in (source, local):
    # Formatting must follow creation, identity check, and explicit disk selection.
    for a, b in [('attach vdisk', 'Get-DiskImage -ImagePath $vhd -ErrorAction Stop | Get-Disk'),
                 ('Get-DiskImage -ImagePath $vhd -ErrorAction Stop | Get-Disk', 'select disk $diskNumber'),
                 ('select disk $diskNumber', 'format quick fs=fat32'),
                 ('Get-Partition -DiskNumber $diskNumber', '/Apply-Image')]:
        assert script.index(a) < script.index(b), (a, b)
    assert 'Refusing to partition an unexpected disk.' in script
    assert 'ISO is already mounted.' in script
    assert 'if ($cleanupSafe) { Remove-Item' in script
    assert 'temporary files retained at ' in script
assert 'Choose a working folder with only ASCII characters' in converter
assert 'Incomplete copy retained at:' in converter
assert '/ScratchDir:$dismScratch' in local
assert 'Get-DiskImage -ImagePath $vhd' in local

spec = importlib.util.spec_from_file_location('packer', root / 'windows/scripts/pack_windows_disk.py')
packer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(packer)
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    source_file, result = tmp / 'bad.img', tmp / 'disk.hvsparse'
    with source_file.open('wb') as f:
        f.truncate(64 * 1024 * 1024)
    try:
        packer.pack(source_file, result, 64 * 1024 * 1024)
    except ValueError:
        pass
    else:
        raise AssertionError('Invalid GPT accepted')
    assert not result.exists(), 'Failed pack left an output'
    try:
        packer.pack(source_file, result, 1)
    except ValueError:
        pass
    else:
        raise AssertionError('Invalid disk size accepted')
print('PASS: payload safeguards and invalid disk fixtures (no Windows disk operations).')
