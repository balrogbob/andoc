#!/usr/bin/env python3
"""Cross-checks andoc's Windows unwind tables against the machine code.

    check_unwind.py [--objdump OBJDUMP] image.exe ... [--obj file.o ...]

For an image (linked by andoc's PE linker), the function table and the
UNWIND_INFO of every function are taken from `objdump -p` (its decoding of
.pdata/.xdata), the code from `objdump -d`, and for each function:

  * every unwind code names the instruction that ends exactly at its
    prologue offset (push REG; sub $N,%rsp; mov %rsp,%rbp or lea K(%rsp),%rbp
    for the frame register; movups/movaps %xmmN (or vmovups),K(%rsp); mov %REG,K(%rsp)),
    the codes are in reverse prologue order and the prologue size is the
    offset of the last one;
  * no other instruction in the prologue changes rsp or a nonvolatile
    register (home-slot stores, nops, the page probe through r11/rax and the
    jump to the probe stub are allowed);
  * every ret is reached by a canonical epilogue: the xmm restores, then
    add $N,%rsp (N = the allocation) or lea K(%rbp),%rsp with a frame
    register, then pops of exactly the pushed registers in reverse order;
  * entries are sorted and do not overlap.

For an ELF object (--obj), every function symbol either has a .pdata entry
(an R_X86_64_32 relocation in .pdata covering its start) or is a true leaf:
no push, no change of rsp, no write to a nonvolatile register.

Prints one line per problem and "check_unwind: N functions OK" at the end;
exits 1 on any problem.
"""
import re
import subprocess
import sys

NONVOL = {"rbx", "rbp", "rsi", "rdi", "r12", "r13", "r14", "r15"} | {
    "xmm%d" % i for i in range(6, 16)}
SUBREGS = {
    "rbx": ["ebx", "bx", "bl", "bh"], "rbp": ["ebp", "bp", "bpl"],
    "rsi": ["esi", "si", "sil"], "rdi": ["edi", "di", "dil"],
    "rsp": ["esp", "sp", "spl"],
}
for i in range(12, 16):
    SUBREGS["r%d" % i] = ["r%dd" % i, "r%dw" % i, "r%db" % i]

problems = []


def bad(msg):
    problems.append(msg)
    print("check_unwind: " + msg)


def canon(reg):
    for full, subs in SUBREGS.items():
        if reg == full or reg in subs:
            return full
    return reg


def disasm(objdump, path, extra=()):
    out = subprocess.run([objdump, "-d", "--no-show-raw-insn", "-M", "suffix"] + list(extra) +
                         [path], capture_output=True, text=True, errors="replace", check=True).stdout
    insns = []   # (addr, text)
    for line in out.splitlines():
        m = re.match(r"^\s*([0-9a-f]+):\s+(.*)$", line)
        if m and m.group(2).strip():
            insns.append((int(m.group(1), 16), m.group(2).strip()))
    return insns


def dest_regs(text):
    """Registers an AT&T instruction writes (its last operand, if a register)."""
    parts = text.split(None, 1)
    mn = parts[0]
    ops = parts[1] if len(parts) > 1 else ""
    if mn.startswith(("cmp", "test", "push", "j", "call", "ret", "nop", "ud2", "ucomi",
                      "comi", "prefetch")) or mn in ("cltq",):
        if mn.startswith("push"):
            return {"rsp"}
        if mn.startswith("call"):
            return set()
        return set()
    if mn.startswith("pop"):
        return {"rsp", canon(ops.strip().lstrip("%"))}
    ops = re.sub(r"#.*", "", ops).strip()
    if not ops:
        return set()
    last = ops.split(",")[-1].strip()
    if last.startswith("%"):
        return {canon(last[1:])}
    return set()


def parse_p(objdump, path):
    out = subprocess.run([objdump, "-p", path], capture_output=True, text=True, errors="replace", check=True).stdout
    table = []
    in_table = False
    for line in out.splitlines():
        if line.startswith("The Function Table"):
            in_table = True
            continue
        if in_table:
            m = re.match(r"^\s*[0-9a-f]+:\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", line)
            if m:
                table.append(tuple(int(x, 16) for x in m.groups()))
            elif line.strip() and not line.startswith("vma"):
                in_table = False
    infos = {}
    cur = None
    for line in out.splitlines():
        m = re.match(r"^\s*([0-9a-f]+) \(rva: [0-9a-f]+\): ([0-9a-f]+) - ([0-9a-f]+)", line)
        if m:
            cur = {"begin": int(m.group(2), 16), "end": int(m.group(3), 16), "codes": []}
            infos[cur["begin"]] = cur
            continue
        if cur is None:
            continue
        m = re.match(r"^\s*Nbr codes: (\d+), Prologue size: 0x([0-9a-f]+), Frame offset: 0x([0-9a-f]+), "
                     r"Frame reg: (\S+)", line)
        if m:
            cur["prolog"] = int(m.group(2), 16)
            cur["foff"] = int(m.group(3), 16) * 16
            cur["freg"] = None if m.group(4) == "none" else m.group(4)
            continue
        m = re.match(r"^\s*Version: (\d+), Flags: (.*)$", line)
        if m:
            cur["version"] = int(m.group(1))
            cur["flags"] = m.group(2).strip()
            continue
        m = re.match(r"^\s*pc\+0x([0-9a-f]+): (.*)$", line)
        if m:
            cur["codes"].append((int(m.group(1), 16), m.group(2).strip()))
    return table, infos


def check_image(objdump, path):
    table, infos = parse_p(objdump, path)
    if not table:
        bad("%s: no function table" % path)
        return 0
    prev_end = 0
    for (b, e, u) in table:
        if b < prev_end:
            bad("%s: entry %x overlaps the previous one" % (path, b))
        prev_end = e
    n = 0
    for (b, e, u) in table:
        info = infos.get(b)
        if info is None:
            bad("%s: no unwind info decoded for %x" % (path, b))
            continue
        n += 1
        # each function on its own: a linear sweep desynchronises on padding
        insns = disasm(objdump, path, ["--start-address=%#x" % b, "--stop-address=%#x" % e])
        insns.append((e, "<end>"))
        idx = {a: i for i, (a, _) in enumerate(insns)}
        check_function(path, b, e, info, insns, idx)
    return n


def insn_at_end(insns, idx, end):
    """The instruction that ends at `end` (the one before the instruction at end)."""
    i = idx.get(end)
    if i is None or i == 0:
        return None, None
    return insns[i - 1]


def check_function(path, b, e, info, insns, idx):
    name = "%s: function %x" % (path, b)
    if info.get("version") != 1 or info.get("flags") != "none":
        bad("%s: version/flags %s/%s" % (name, info.get("version"), info.get("flags")))
    codes = info["codes"]
    if not codes:
        bad("%s: no unwind codes" % name)
        return
    offs = [o for o, _ in codes]
    if offs != sorted(offs, reverse=True) or len(set(offs)) != len(offs):
        bad("%s: codes not in reverse prologue order: %s" % (name, offs))
    if info["prolog"] != offs[0]:
        bad("%s: prologue size %#x, last code at %#x" % (name, info["prolog"], offs[0]))
    pushes, alloc, xmm = [], 0, []
    described = set()
    for off, desc in reversed(codes):
        a, text = insn_at_end(insns, idx, b + off)
        if a is None:
            bad("%s: no instruction ends at pc+%#x (%s)" % (name, off, desc))
            continue
        described.add(a)
        m = re.match(r"push (\w+)$", desc)
        if m:
            pushes.append(m.group(1))
            if not re.match(r"push[q]?\s+%" + m.group(1) + r"$", text):
                bad("%s: pc+%#x: '%s' described as push %s" % (name, off, text, m.group(1)))
            continue
        m = re.match(r"alloc (small|large) area: rsp = rsp - 0x([0-9a-f]+)$", desc)
        if m:
            alloc = int(m.group(2), 16)
            mm = re.match(r"sub[q]?\s+\$0x([0-9a-f]+),%rsp$", text)
            if not mm or int(mm.group(1), 16) != alloc:
                bad("%s: pc+%#x: '%s' described as sub $%#x,%%rsp" % (name, off, text, alloc))
            continue
        m = re.match(r"FPReg: (\w+) = rsp \+ 0x([0-9a-f]+)", desc)
        if m:
            reg, k = m.group(1), int(m.group(2), 16)
            if reg != info["freg"] or k != info["foff"]:
                bad("%s: set_fpreg %s+%#x vs header %s+%#x" % (name, reg, k, info["freg"], info["foff"]))
            ok = (k == 0 and re.match(r"mov[q]?\s+%rsp,%" + reg + "$", text)) or \
                 re.match(r"lea[q]?\s+0x%x\(%%rsp\),%%%s$" % (k, reg), text)
            if not ok:
                bad("%s: pc+%#x: '%s' described as setting %s = rsp+%#x" % (name, off, text, reg, k))
            continue
        m = re.match(r"save (xmm\d+) at rsp \+ 0x([0-9a-f]+)", desc)
        if m:
            reg, k = m.group(1), int(m.group(2), 16)
            xmm.append((reg, k))
            if info["freg"]:
                bad("%s: xmm save with a frame register (offset base differs)" % name)
            if not re.match(r"v?mov[au]p[sd]\s+%%%s,(0x%x)?\(%%rsp\)$" % (reg, k), text):
                bad("%s: pc+%#x: '%s' described as saving %s at rsp+%#x" % (name, off, text, reg, k))
            continue
        m = re.match(r"save (\w+) at rsp \+ 0x([0-9a-f]+)", desc)
        if m:
            reg, k = m.group(1), int(m.group(2), 16)
            if not re.match(r"mov[q]?\s+%%%s,(0x%x)?\(%%rsp\)$" % (reg, k), text):
                bad("%s: pc+%#x: '%s' described as saving %s at rsp+%#x" % (name, off, text, reg, k))
            continue
        bad("%s: unknown unwind code '%s'" % (name, desc))

    # Undescribed instructions in the prologue.
    i = idx.get(b)
    if i is None:
        bad("%s: no instruction at the function start" % name)
        return
    while i < len(insns) and insns[i][0] < b + info["prolog"]:
        a, text = insns[i]
        if a not in described:
            w = dest_regs(text)
            if "rsp" in w or w & NONVOL:
                bad("%s: undescribed prologue instruction '%s' writes %s" % (name, text, sorted(w)))
            if text.startswith(("call", "ret", "push", "pop")):
                bad("%s: '%s' inside the prologue" % (name, text))
        i += 1

    # Epilogues.
    j = idx.get(b)
    while j < len(insns) and insns[j][0] < e:
        a, text = insns[j]
        if re.match(r"ret[q]?$", text):
            check_epilogue(name, insns, j, pushes, alloc, xmm, info)
        j += 1


def check_epilogue(name, insns, j, pushes, alloc, xmm, info):
    k = j - 1
    for reg in pushes:   # popped in reverse order: the last pop is the first push
        if k < 0 or not re.match(r"pop[q]?\s+%" + reg + "$", insns[k][1]):
            bad("%s: epilogue at %x: expected pop %%%s, found '%s'" %
                (name, insns[j][0], reg, insns[k][1] if k >= 0 else "?"))
            return
        k -= 1
    if info["freg"]:
        if not re.match(r"lea[q]?\s+(-?0x[0-9a-f]+)?\(%%%s\),%%rsp$" % info["freg"], insns[k][1]):
            bad("%s: epilogue at %x: expected lea K(%%%s),%%rsp, found '%s'" %
                (name, insns[j][0], info["freg"], insns[k][1]))
            return
        k -= 1
    elif alloc:
        mm = re.match(r"add[q]?\s+\$0x([0-9a-f]+),%rsp$", insns[k][1])
        if not mm or int(mm.group(1), 16) != alloc:
            bad("%s: epilogue at %x: expected add $%#x,%%rsp, found '%s'" %
                (name, insns[j][0], alloc, insns[k][1]))
            return
        k -= 1
    for reg, off in reversed(xmm):
        if not re.match(r"v?mov[au]p[sd]\s+(0x%x)?\(%%rsp\),%%%s$" % (off, reg), insns[k][1]):
            bad("%s: epilogue at %x: expected the restore of %s from rsp+%#x, found '%s'" %
                (name, insns[j][0], reg, off, insns[k][1]))
            return
        k -= 1


def check_obj(objdump, readelf, path):
    syms = subprocess.run([readelf, "-sW", path], capture_output=True, text=True, errors="replace", check=True).stdout
    secs = subprocess.run([readelf, "-SW", path], capture_output=True, text=True, errors="replace", check=True).stdout
    secnames = {}
    for line in secs.splitlines():
        m = re.match(r"^\s*\[\s*(\d+)\]\s+(\S+)", line)
        if m:
            secnames[int(m.group(1))] = m.group(2)
    funcs = []
    for line in syms.splitlines():
        f = line.split()
        if len(f) >= 8 and f[3] == "FUNC" and f[6].isdigit():
            funcs.append((secnames[int(f[6])], int(f[1], 16), int(f[2], 0), f[7]))
    rel = subprocess.run([readelf, "-rW", path], capture_output=True, text=True, errors="replace", check=True).stdout
    covered = set()   # (section, offset) of every RUNTIME_FUNCTION begin
    sec = None
    k = 0
    for line in rel.splitlines():
        m = re.match(r"^Relocation section '\.rela(\S+)'", line)
        if m:
            sec = m.group(1)
            k = 0
            continue
        if sec != ".pdata":
            continue
        f = line.split()
        if len(f) >= 7 and f[2] == "R_X86_64_32":
            if k % 3 == 0:
                covered.add((f[4], int(f[6], 16)))
            k += 1
    n = 0
    for (s, value, size, fname) in funcs:
        n += 1
        if (s, value) in covered:
            continue
        # a function without an entry must be a true leaf
        insns = disasm(objdump, path, ["-j", s, "--start-address=%#x" % value,
                                       "--stop-address=%#x" % (value + size)])
        body = [t for a, t in insns]
        for t in body:
            w = dest_regs(t)
            if t.startswith(("push", "pop")) or "rsp" in w or w & NONVOL:
                bad("%s: %s has no .pdata entry but '%s' changes the stack or a nonvolatile "
                    "register" % (path, fname, t))
                break
    return n


def main():
    args = sys.argv[1:]
    objdump = "x86_64-w64-mingw32-objdump"
    readelf = "readelf"
    if args[:1] == ["--objdump"]:
        objdump, args = args[1], args[2:]
    n = 0
    objs = False
    for a in args:
        if a == "--obj":
            objs = True
            continue
        n += check_obj(objdump, readelf, a) if objs else check_image(objdump, a)
    if problems:
        print("check_unwind: %d problems" % len(problems))
        sys.exit(1)
    print("check_unwind: %d functions OK" % n)


if __name__ == "__main__":
    main()
