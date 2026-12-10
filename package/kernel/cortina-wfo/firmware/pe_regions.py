#!/usr/bin/env python3
"""Print the usage of each PE IMEM region and fail when one overflows."""
from pathlib import Path
import struct
import sys

REGIONS = (
    ('boot', 0xbfc00000, 0xbfc00180),
    ('vector', 0xbfc00180, 0xbfc00380),
    ('exception', 0xbfc00380, 0xbfc00400),
    ('low', 0xbfc00400, 0xbfc02000),
    ('high', 0xbfc02400, 0xbfc08000),
)


def sections(path):
    data = Path(path).read_bytes()
    if data[:6] != b'\x7fELF\x01\x01':
        raise ValueError('expected a little-endian ELF32 image')
    offset = struct.unpack_from('<I', data, 32)[0]
    size, count = struct.unpack_from('<HH', data, 46)
    for index in range(count):
        _, _, flags, address, _, length, *_ = struct.unpack_from(
            '<10I', data, offset + index * size)
        if flags & 2 and length:  # SHF_ALLOC
            yield address, length


def main(path):
    allocated = list(sections(path))
    failed = False
    for name, start, end in REGIONS:
        top = max([a + n for a, n in allocated if start <= a < end] or [start])
        print(f'  {name:<10} {top - start:5} / {end - start:5} bytes, '
              f'{end - top:5} free')
        failed |= top > end
    outside = [a for a, _ in allocated
               if not any(start <= a < end for _, start, end in REGIONS)]
    if outside:
        print('  sections outside IMEM: ' + ', '.join(f'0x{a:08x}' for a in outside))
    return 1 if failed or outside else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
