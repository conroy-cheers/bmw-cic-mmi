#!/usr/bin/env python3
"""Check a CarPlay installer stick (a directory): are all its parts there and whole?"""
import re
import struct
import sys
from pathlib import Path

PROGRAMS = ('CPPlugin.so', 'libcicplay.so', 'auxsrc', 'cicaalive', 'dspload')
BLOBS = ('', '_2363004', '_2362340', '_2362232', '_2026684')


def fnv1a(data):
    h = 0x811c9dc5
    for c in data:
        h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h


def main():
    usb, bad = Path(sys.argv[1]), []

    def need(ok, what):
        print(('  ok   ' if ok else '  BAD  ') + what)
        if not ok:
            bad.append(what)

    def data(name):
        p = usb / name
        return p.read_bytes() if p.is_file() else b''

    for name in PROGRAMS:
        d = data(f'CPL/{name}')
        need(d[:6] == b'\x7fELF\x01\x01' and d[18:20] == b'\x2a\0', f'CPL/{name}: SH4 little-endian, {len(d)} bytes')
    for image in BLOBS:
        d, ok = data(f'CPL/h264blob{image}.bin'), False
        if len(d) > 20:
            magic, fmt, _, size, want = struct.unpack_from('<5I', d)
            ok = magic == 0x42504141 and fmt == 1 and size == len(d) - 20 and want == fnv1a(d[20:])
        need(ok, f'CPL/h264blob{image}.bin: header and checksum')
    # the HMI shows a row whose action is not declared, but nothing happens when it is pushed
    xml = data('CPL/CPPlugin.xml').decode()
    declared = set(re.findall(r'<(?:raAction|hmiAction) id="(\d+)"', xml))
    used = set(re.findall(r'action="(\d+)"', xml))
    need(bool(used) and used <= declared, ' '.join(['CPL/CPPlugin.xml: every action declared', *sorted(used - declared)]))
    for name in ('copie_scr.sh', 'VERSION', 'CPL/CPPlugin.manifest', 'CPL/install.sh', 'CPL/fw/rtl8821c_fw.bin',
                 'CPLSET/switches.list'):
        need(bool(data(name)), name)
    need(any((usb / 'ICONS').glob('*.png')), 'ICONS/')
    need(not (usb / 'MFI').exists(), 'no MFi identity')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
