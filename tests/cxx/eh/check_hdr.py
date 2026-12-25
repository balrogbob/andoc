#!/usr/bin/env python3
"""check_hdr.py FILE...: checks .eh_frame_hdr against readelf's reading of
.eh_frame: every function in the table, sorted, with its own FDE."""
import re
import struct
import subprocess
import sys


def check(path):
    data = open(path, "rb").read()
    phoff, = struct.unpack_from("<Q", data, 32)
    phnum, = struct.unpack_from("<H", data, 56)
    segs = [struct.unpack_from("<IIQQQQQQ", data, phoff + 56 * i) for i in range(phnum)]
    hdr = [s for s in segs if s[0] == 0x6474E550]
    if len(hdr) != 1:
        return "no PT_GNU_EH_FRAME"
    _, _, off, addr, _, size, _, _ = hdr[0]
    if data[off:off + 4] != b"\x01\x1b\x03\x3b":
        return "encodings"
    ptr, count = struct.unpack_from("<iI", data, off + 4)
    eh = addr + 4 + ptr
    if size != 12 + 8 * count:
        return "size"
    table = [struct.unpack_from("<ii", data, off + 12 + 8 * i) for i in range(count)]
    if table != sorted(table):
        return "not sorted"
    text = subprocess.run(["readelf", "--debug-dump=frames", "-W", path], capture_output=True, text=True)
    if "arning" in text.stderr:
        return text.stderr
    fdes = re.findall(r"^([0-9a-f]+) \S+ \S+ FDE cie=\S+ pc=([0-9a-f]+)\.\.", text.stdout, re.M)
    want = sorted((int(pc, 16), eh + int(at, 16)) for at, pc in fdes)
    if want != [(addr + f, addr + d) for f, d in table]:
        return "table differs from .eh_frame"
    return None


bad = 0
for p in sys.argv[1:]:
    e = check(p)
    if e:
        print("%s: %s" % (p, e))
        bad = 1
sys.exit(bad)
