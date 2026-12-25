#!/usr/bin/env python3
"""cfi_check.py OURS GAS: compares the .eh_frame of two objects made from the
same assembly, as readelf interprets it. The order and padding may differ."""
import re
import subprocess
import sys


def frames(path):
    text = subprocess.run(["readelf", "-W", "--debug-dump=frames-interp", path], capture_output=True, text=True)
    if "arning" in text.stderr:
        sys.exit("%s: %s" % (path, text.stderr))
    cies, out = {}, []
    for part in re.split(r"\n(?=[0-9a-f]{8} )", text.stdout):
        m = re.match(r"([0-9a-f]{8}) \S+ \S+ (CIE|FDE)(.*)\n?((?:.*\n?)*)", part.strip("\n"))
        if not m:
            continue
        rows = tuple(" ".join(r.split()) for r in m[4].split("\n") if r.strip())
        if m[2] == "CIE":
            cies[m[1]] = (m[3].strip(), rows)
        else:
            cie = re.search(r"cie=([0-9a-f]+)", m[3])[1]
            # gas may put a function's first instructions into a CIE of its own
            out.append((m[3].split("pc=")[1], rows or cies[cie][1], cies[cie][0]))
    relocs = subprocess.run(["readelf", "-rW", path], capture_output=True, text=True).stdout
    part = re.search(r"section '\.rela\.eh_frame'.*\n.*\n((?:.+\n)*)", relocs)
    names = sorted(tuple(r.split()[2:]) for r in part[1].splitlines()) if part else []
    # The addresses of functions show in the FDEs; what is compared of the
    # relocations are the symbols and places of the others.
    return sorted(out), [n for n in names if n[0] != "R_X86_64_PC32" or "gxx" in " ".join(n)]


a, b = frames(sys.argv[1]), frames(sys.argv[2])
if a != b:
    print("%s: differs from gas" % sys.argv[1])
    for x, y in zip(a[0], b[0]):
        if x != y:
            print("ours", x, "\ngas ", y)
            break
    print(len(a[0]), len(b[0]))
    for x, y in zip(a[1], b[1]):
        if x != y:
            print(x, y)
            break
    sys.exit(1)
print("%d functions" % len(a[0]))
