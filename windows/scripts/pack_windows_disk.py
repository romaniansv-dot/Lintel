#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read a GPT virtual disk and create an exclusive HVSPARSE transport file."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct

CHUNK = 1024 * 1024

def pack(source, destination, logical_bytes):
    if not 64 * 1024 * 1024 <= logical_bytes <= 512 * 1024**3:
        raise ValueError('Logical disk size is outside supported bounds')
    source, destination = str(source), Path(destination)
    device = re.fullmatch(r'\\\\\.\\PhysicalDrive[0-9]+', source, re.IGNORECASE) is not None
    if device and os.name != 'nt':
        raise ValueError('Windows device paths require Windows')
    if not device and (Path(source).is_symlink() or not Path(source).is_file() or Path(source).stat().st_size != logical_bytes):
        raise ValueError('Source must be a regular, correctly sized disk or an attached Windows virtual disk')
    created = False
    try:
        with open(source, 'rb', buffering=0) as disk:
            header = disk.read(1024)
            if len(header) != 1024 or header[510:512] != b'\x55\xaa' or header[512:520] != b'EFI PART':
                raise ValueError('Expected a GPT disk with a protective MBR')
            disk.seek(0)
            with destination.open('xb') as output:
                created = True
                output.write(b'HVSPARSE' + struct.pack('<Q', logical_bytes))
                offset = 0
                while offset < logical_bytes:
                    wanted = min(CHUNK, logical_bytes - offset)
                    block = disk.read(wanted)
                    if len(block) != wanted:
                        raise ValueError('Disk read ended before its declared logical size')
                    if block.count(0) != len(block):
                        output.write(struct.pack('<QQ', offset, len(block)))
                        output.write(block)
                    offset += len(block)
                    if offset % (4 * 1024**3) == 0:
                        print('Packed', offset // 1024**3, 'of', logical_bytes // 1024**3, 'GiB', flush=True)
                output.write(struct.pack('<QQ', 0, 0))
                output.flush()
                os.fsync(output.fileno())
        with destination.open('rb') as final:
            digest = hashlib.file_digest(final, 'sha256').hexdigest()
        return digest
    except BaseException:
        if created:
            destination.unlink(missing_ok=True)
        raise

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('source')
    parser.add_argument('destination')
    parser.add_argument('--logical-bytes', type=int, required=True)
    args = parser.parse_args()
    digest = pack(args.source, args.destination, args.logical_bytes)
    Path(args.destination).with_name('SHA256SUMS').write_text(digest + '  ' + Path(args.destination).name + '\n')
    print('Prepared disk SHA-256:', digest)

if __name__ == '__main__': main()