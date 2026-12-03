"""Validate a thin ARM64 iPhone dylib without trusting its name or file(1)."""
import pathlib
import struct
import sys


def verify(path):
    data = pathlib.Path(path).read_bytes()
    if len(data) < 32:
        raise ValueError('truncated Mach-O')
    magic, cpu, subtype, kind, ncmds, size, flags, reserved = struct.unpack_from('<8I', data)
    if (magic, cpu, kind) != (0xFEEDFACF, 0x0100000C, 6):
        raise ValueError('expected thin ARM64 MH_DYLIB')
    if 32 + size > len(data):
        raise ValueError('truncated command table')
    offset = 32
    platforms = []
    for _ in range(ncmds):
        cmd, length = struct.unpack_from('<II', data, offset)
        if length < 8 or offset + length > 32 + size:
            raise ValueError('invalid load command')
        if cmd == 0x32:  # LC_BUILD_VERSION
            if length < 24:
                raise ValueError('short LC_BUILD_VERSION')
            platform, minimum, sdk, tools = struct.unpack_from('<4I', data, offset + 8)
            platforms.append(platform)
            if platform != 2 or minimum != 0x00100000:
                raise ValueError(f'expected iOS device/minimum 16.0, got {platform}/{minimum:#x}')
        if cmd in (0x24, 0x25, 0x2F, 0x30):
            raise ValueError('unexpected legacy platform load command')
        if cmd == 0x1D:
            raise ValueError('distribution dylib must be unsigned')
        offset += length
    if offset != 32 + size or platforms != [2]:
        raise ValueError('missing or ambiguous iOS platform metadata')
    print(f'{path}: ARM64 MH_DYLIB, iOS device, minimum 16.0, unsigned')


if __name__ == '__main__':
    for arg in sys.argv[1:]:
        verify(arg)
