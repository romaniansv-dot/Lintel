#!/usr/bin/env python3
"""Create a read-only Lintel helper disk from an extracted virtio-win ISO.

Requires mtools. Takes no Windows disk as input and never modifies one.
"""
import argparse
import hashlib
import pathlib
import struct
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('extracted_iso', type=pathlib.Path)
parser.add_argument('output', type=pathlib.Path)
a = parser.parse_args()
# Only use the Windows 11 ARM64 NetKVM package; never follow symlinks.
choices = [p for p in a.extracted_iso.rglob('*') if p.is_dir() and
           tuple(x.lower() for x in p.parts[-3:]) == ('netkvm', 'w11', 'arm64')]
if len(choices) != 1:
    raise SystemExit('Expected exactly one NetKVM/w11/ARM64 driver directory')
driver = choices[0]
files = sorted(p for p in driver.iterdir() if p.is_file() and not p.is_symlink())
exts = {p.suffix.lower() for p in files}
if not {'.inf', '.sys', '.cat'}.issubset(exts):
    raise SystemExit('Incomplete NetKVM driver package: expected INF, SYS and CAT')
if not any(p.name.lower() == 'netkvm.inf' for p in files):
    raise SystemExit('Expected netkvm.inf in the driver package')
if a.output.exists():
    raise SystemExit('Refusing to overwrite output')
# 128 MiB disk, one partition at 1 MiB. Explicit MBR; no host disk tools.
sectors = 128 * 1024 * 1024 // 512
start = 2048
length = sectors - start
mbr = bytearray(512)
mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\0\2\0', 0x0c, b'\xfe\xff\xff', start, length)
mbr[510:512] = b'\x55\xaa'
with a.output.open('xb') as f:
    f.truncate(sectors * 512)
    f.seek(0)
    f.write(mbr)
image = str(a.output) + '@@' + str(start * 512)
subprocess.run(['mformat', '-i', image, '-F', '-T', str(length), '-v', 'LINTELNET', '::'], check=True)
subprocess.run(['mcopy', '-i', image, *map(str, files), '::/'], check=True)
listing = subprocess.run(['mdir', '-i', image, '::/'], check=True, capture_output=True, text=True).stdout
if 'NETKVM' not in listing.upper():
    raise SystemExit('Driver disk verification failed')
h = hashlib.sha256()
with a.output.open('rb') as f:
    for chunk in iter(lambda: f.read(1024 * 1024), b''): h.update(chunk)
print('Built', a.output, 'SHA256', h.hexdigest())
