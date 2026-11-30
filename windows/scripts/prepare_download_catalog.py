#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Fetch upstream firmware only to verify pins and generate runtime SHA-256.

Firmware is NOT bundled in the IPA. User-initiated runtime downloads use these
immutable URLs, sizes, Git object pins, and build-generated SHA-256 values.
"""
import bz2
import hashlib
import json
from pathlib import Path
import urllib.request

CATALOG = Path(__file__).resolve().parents[1] / 'ios/Sources/Resources/runtime-downloads.json'

def verify_asset(asset, compressed):
    if len(compressed) != asset['compressedBytes']:
        raise ValueError('Unexpected compressed size: ' + asset['filename'])
    blob = b'blob ' + str(len(compressed)).encode() + b'\0' + compressed
    if hashlib.sha1(blob).hexdigest() != asset['gitBlob']:
        raise ValueError('Upstream Git fingerprint mismatch: ' + asset['filename'])
    decoder = bz2.BZ2Decompressor()
    expanded = decoder.decompress(compressed, max_length=67_108_865)
    if not decoder.eof or decoder.unused_data or not 1_048_576 <= len(expanded) <= 67_108_864:
        raise ValueError('Invalid or oversized firmware stream: ' + asset['filename'])
    return hashlib.sha256(compressed).hexdigest(), len(expanded)

def main():
    assets = json.loads(CATALOG.read_text())
    for asset in assets:
        if not asset['url'].startswith('https://raw.githubusercontent.com/qemu/qemu/ae35f033b874c627d81d51070187fbf55f0bf1a7/pc-bios/'):
            raise ValueError('Unpinned firmware URL')
        request = urllib.request.Request(asset['url'], headers={'User-Agent': 'Lintel-build-verification'})
        with urllib.request.urlopen(request, timeout=60) as response:
            if response.status != 200 or not response.url.startswith('https://'):
                raise ValueError('Unexpected firmware response')
            compressed = response.read(asset['compressedBytes'] + 1)
        digest, count = verify_asset(asset, compressed)
        asset['sha256'] = digest
        print(asset['filename'], 'verified', 'compressed=', len(compressed), 'expanded=', count, 'sha256=', digest)
    CATALOG.write_text(json.dumps(assets, indent=2) + '\n')

if __name__ == '__main__':
    main()
