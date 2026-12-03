"""Fail closed on unexpected inputs, including the native dependency override."""
import json
import pathlib
import subprocess

root = pathlib.Path(__file__).resolve().parents[2]
pins = json.loads((root / 'ci/ios-dxmt/pins.json').read_text())
for path, expected in pins.items():
    actual = subprocess.check_output(['git', '-C', str(root / path), 'rev-parse', 'HEAD'], text=True).strip()
    if actual != expected:
        raise SystemExit(f'{path}: expected {expected}, got {actual}')
    print(f'{path}: {actual}')
wrap = (root / 'upstream-dxmt/subprojects/directx-native.wrap').read_text()
if 'revision = 7258be1c56cdbf1e55c56b1bc4a866169c8ca0da' not in wrap:
    raise SystemExit('Review changed DXMT wrap before overriding directx-native')
print('Using renderer-compatible directx-native override 942bd55, not DXMT wrap 7258be1')
