#!/usr/bin/env python3
"""Run time and code size of C++ programs, andoc++ against g++ -O2.

run.py [--runs N] [--cc CMD]... [--arch aarch64] [name...]
Configurations: andoc (its own library), g++ (its own library), and g++ho (g++
with andoc's headers: the difference in code generation alone). For aarch64 the
programs run under qemu (the times mean little) and sizes are compared with
clang++ --target with andoc's headers.
"""
import argparse, glob, os, re, subprocess, sys, time

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.abspath(here + "/../../..")
p = argparse.ArgumentParser()
p.add_argument("--runs", type=int, default=5)
p.add_argument("--arch", default="x86_64")
p.add_argument("--out", default=root + "/tests/out/benchcxx")
p.add_argument("--andoc", default=root + "/andoc")
p.add_argument("--only", default="", help="comma-separated configurations")
p.add_argument("names", nargs="*")
a = p.parse_args()
os.makedirs(a.out, exist_ok=True)
os.environ.setdefault("ANDOC_RESOURCE_DIR", root)
lib = f"{root}/lib/{a.arch}"
ours = ["-nostdinc++", "-isystem", root + "/include/c++"]
libs = [f"{lib}/libandocstd_gnu.a", f"{lib}/libandocxx.a", f"{lib}/libandoc_rt.a", "-lm", "-lc"]
if a.arch == "x86_64":
    conf = {
        "andoc": ([a.andoc, "-O2"], [a.andoc], []),
        "g++": (["g++", "-O2"], ["g++"], []),
        "g++ho": (["g++", "-O2", "-w"] + ours, ["g++", "-nodefaultlibs"], libs),
    }
    run = []
else:
    t = ["--target=aarch64-linux-gnu"]
    conf = {
        "andoc": ([a.andoc, "-O2"] + t, [a.andoc] + t, []),
        "clang": (["clang++", "-O2", "-w"] + t + ours, None, []),
    }
    run = ["qemu-aarch64", "-L", "/usr/aarch64-linux-gnu"]
if a.only:
    conf = {k: v for k, v in conf.items() if k in a.only.split(",")}


def text(obj):
    """Bytes of code; bytes of all that is loaded."""
    out = subprocess.run(["readelf", "-SW", obj], capture_output=True, text=True).stdout
    code = all_ = 0
    for m in re.finditer(r"\] (\S+)\s+(\S+)\s+\S+ \S+ (\S+) \S+\s+([A-Z]*)", out):
        n = int(m[3], 16)
        if "A" in m[4] and m[2] != "NOBITS":
            all_ += n
            if "X" in m[4]:
                code += n
    return code, all_


names = a.names or sorted(os.path.basename(f)[:-4] for f in glob.glob(here + "/*.cpp"))
print("%-11s" % "" + "".join("%30s" % c for c in conf))
print("%-11s" % "" + "    run ms   .text  loaded cc ms" * len(conf))
bad = 0
ratio = {c: [1.0, 1.0, 0] for c in conf}
for n in names:
    line, ref, outs = "%-11s" % n, None, {}
    for c, (cc, ld, libs_) in conf.items():
        obj, exe = f"{a.out}/{n}.{a.arch}.{c}.o", f"{a.out}/{n}.{a.arch}.{c}"
        cct = 1e9
        for _ in range(3 if a.runs > 1 else 1):
            t0 = time.perf_counter()
            r = subprocess.run(cc + ["-std=c++17", "-c", f"{here}/{n}.cpp", "-o", obj])
            cct = min(cct, time.perf_counter() - t0)
        if r.returncode:
            line += "%30s" % "FAILED"
            bad = 1
            continue
        code, loaded = text(obj)
        best = 0
        if ld:
            subprocess.run(ld + [obj] + libs_ + ["-o", exe], check=True)
            best = 1e9
            for _ in range(a.runs):
                t0 = time.perf_counter()
                r = subprocess.run(run + [exe], capture_output=True, text=True)
                best = min(best, time.perf_counter() - t0)
            outs[c] = (r.returncode, r.stdout)
        line += "%9.1f%8d%8d%6d" % (best * 1e3, code, loaded, cct * 1e3)
        ratio[c][0] *= best or 1
        ratio[c][1] *= code
        ratio[c][2] += 1
    if a.arch != "x86_64" and "andoc" in outs:
        try:
            outs["x86_64"] = (0, open(f"{a.out}/{n}.out").read())
        except OSError:
            pass
    elif "andoc" in outs:
        open(f"{a.out}/{n}.out", "w").write(outs[max(outs)][1])
    if len(set(outs.values())) > 1:
        line += "  DIFFERENT OUTPUT"
        bad = 1
    print(line, flush=True)
line = "%-11s" % "geomean"
for c, (t, s, k) in ratio.items():
    line += "%9.1f%8d%14s" % (t ** (1 / k) * 1e3 if k else 0, s ** (1 / k) if k else 0, "")
print(line)
sys.exit(bad)
