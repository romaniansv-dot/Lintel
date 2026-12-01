#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import hashlib, importlib.util, struct, tempfile
root=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('packer',root/'windows/scripts/pack_windows_disk.py')
p=importlib.util.module_from_spec(spec);spec.loader.exec_module(p)
with tempfile.TemporaryDirectory() as d:
 d=Path(d);src=d/'gpt.img';dst=d/'out.hvsparse';total=64*1024*1024
 with src.open('wb') as f:
  f.truncate(total);f.seek(510);f.write(b'\x55\xaaEFI PART');f.seek(7*1024*1024);f.write(b'WINDOWS-FIXTURE')
 checksum=p.pack(src,dst,total)
 assert checksum==hashlib.sha256(dst.read_bytes()).hexdigest()
 reconstructed=d/'roundtrip.img'
 with reconstructed.open('wb') as f: f.truncate(total)
 with dst.open('rb') as packed,reconstructed.open('r+b') as target:
  assert packed.read(8)==b'HVSPARSE';assert struct.unpack('<Q',packed.read(8))[0]==total
  while True:
   offset,length=struct.unpack('<QQ',packed.read(16))
   if not length:assert offset==0 and packed.read()==b'';break
   assert offset+length<=total
   block=packed.read(length);assert len(block)==length
   target.seek(offset);target.write(block)
 assert hashlib.sha256(src.read_bytes()).digest()==hashlib.sha256(reconstructed.read_bytes()).digest()
 old=dst.read_bytes()
 try:p.pack(src,dst,total)
 except FileExistsError:pass
 else:raise AssertionError('Existing output was overwritten')
 assert dst.read_bytes()==old
print('PASS: real packer roundtrip, output SHA-256 and no-overwrite fixture. No Windows media used.')
