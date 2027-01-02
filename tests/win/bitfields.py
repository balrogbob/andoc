#!/usr/bin/env python3
"""Writes a program that shows how structures with bit-fields are laid out.

    bitfields.py c|c++ SEED COUNT > program

It has the shapes of FIXED and COUNT random ones. For each it prints the size
and the alignment, where the members that are not bit-fields lie, the bytes
after each member alone was written (ones over zeros and zeros over ones),
those of an initialized object, and the values read from it while the program
runs and in constant expressions. tests/win/bitfield_check.sh compares what
it prints when andoc and when mingw-w64 gcc compiled it.
"""
import random
import re
import sys

P = "__attribute__((packed))"
GCC, MS = "__attribute__((gcc_struct))", "__attribute__((ms_struct))"

# (kind, attribute, #pragma pack or 0, members)
FIXED = [
    ("struct", "", 0, "int f:4; char buf[10];"),
    ("struct", P, 0, "char c; int i; int b:3;"),
    ("struct", "", 0, "char c:3; int i:5; short s:2;"),
    ("struct", "", 0, "int a:3; int :0; char c;"),
    ("struct", "", 0, "char a; long long b:3; int c:4;"),
    ("struct", "", 0, "char a; int :0; char b;"),           # no bit-field before it
    ("struct", "", 0, "char a:1; int :0; char b;"),
    ("struct", "", 0, "char a:1; short :0; int :0; char b;"),
    ("struct", "", 0, "char a; char b:1; int :0;"),
    ("struct", P, 0, "char a; char b:3; int :0; char c;"),
    ("struct", "", 0, "char a:1; int :5; char b;"),         # an unnamed one counts
    ("struct", "", 0, "int :5; char b;"),
    ("struct", "", 0, "int a:20; int b:12; int c:1;"),
    ("struct", "", 0, "int a:20; int b:13; int c:1;"),
    ("struct", "", 0, "int a:3; unsigned b:3; enum E c:3; long d:3; int e;"),
    ("struct", "", 0, "char a; int b:3; short c;"),
    ("struct", "", 0, "bool a:1; char b:7; unsigned char c:1; short d:9;"),
    ("struct", "", 0, "long long a:33; long long b:31; long long c:1;"),
    ("struct", "", 0, "long long a:33; long long b:32; char c;"),
    ("struct", "", 0, "char a; int b:3 %s; char c;" % P),
    ("struct", "", 0, "char a; int b:3 %s; int c:30;" % P),
    ("struct", "", 0, "char a; int b:3 %s; int :0; int c:3;" % P),
    ("struct", "", 0, "int a:3; int b:3 __attribute__((aligned(16)));"),
    ("struct", "", 0, "short a:3; int b:3 __attribute__((aligned(16)));"),
    ("struct", "", 0, "char a; int b:3 __attribute__((packed, aligned(4)));"),
    ("struct", "", 1, "char a; int b:3; int c:30; char d;"),
    ("struct", "", 2, "char a; int b:3; long long :0; char c;"),
    ("struct", "", 4, "char a; long long b:40; int c:3;"),
    ("struct", P, 4, "char a; int b:23; char c __attribute__((aligned(16)));"),   # see without_quirk
    ("struct", P, 4, "char a; int b:25; char c:3 __attribute__((aligned(16)));"),
    ("union", "", 0, "char a:1; int b:3; short c:9;"),
    ("union", "", 0, "char a:1; int :0; char c;"),
    ("union", "", 0, "char a; int :9;"),
    ("union", P, 0, "int a:9; char c;"),
    ("union", "", 1, "int a:3; int b:17;"),
    ("struct", GCC, 0, "int f:4; char buf[10];"),
    ("struct", GCC, 0, "char c:3; int i:5; short s:2;"),
    ("struct", MS, 0, "char c:3; int i:5; short s:2;"),
]

TYPES = [("char", 8, 1), ("signed char", 8, 1), ("unsigned char", 8, 0), ("short", 16, 1),
         ("unsigned short", 16, 0), ("int", 32, 1), ("int", 32, 1), ("unsigned", 32, 0), ("long", 32, 1),
         ("unsigned long", 32, 0), ("long long", 64, 1), ("unsigned long long", 64, 0), ("bool", 1, 0),
         ("enum E", 32, 0)]
BY_NAME = {t[0]: t for t in TYPES}
PLAIN = ["char", "short", "int", "long long", "double", "char *", "struct Small"]


class Member:
    """text: the declaration; name: None without one; width: -1 if it is no bit-field."""

    def __init__(self, text):
        self.text = text
        text = text.removeprefix("struct { ").removesuffix("; }")   # an anonymous one
        head, colon, tail = text.partition(":")
        self.width = int(tail.split()[0]) if colon else -1
        words = head.split("__attribute__")[0].split()
        self.array = "[" in words[-1]
        self.name = None
        if not (colon and head.endswith(" ") and " ".join(words) in BY_NAME):
            self.name = words.pop().split("[")[0]
        self.type = " ".join(words)
        self.scalar = not self.array and (self.type in BY_NAME or self.type in ("double", "char *"))

    def signed(self):
        return BY_NAME[self.type][2]


def random_members(r, prefix, union, cxx):
    out = []
    base = r.choice(TYPES)
    for i in range(r.randint(1, 3 if union else 7)):
        attr = ""
        if r.random() < 0.3:
            t = r.choice(PLAIN)
            if r.random() < 0.1:
                attr = " __attribute__((%s))" % r.choice(["packed", "aligned(8)", "aligned(16)"])
            if t == "struct Small" and cxx and r.random() < 0.5:
                t, attr = "[[no_unique_address]] struct Empty", ""
            if t == "struct Small" and r.random() < 0.5:   # anonymous
                out.append("struct { %s %s%d; }" % (r.choice(["int", "long long"]), prefix, i))
                continue
            out.append("%s %s%d%s%s" % (t, prefix, i, r.choice(["", "", "", "[3]"]) if t == "char" else "", attr))
            continue
        if r.random() < 0.5:
            base = r.choice(TYPES)
        t, bits, _ = base
        if r.random() < 0.12:
            attr = " __attribute__((aligned(%d)))" % r.choice([4, 16]) if r.random() < 0.15 else ""
            out.append("%s :%d%s" % (t, 0 if r.random() < 0.6 else r.randint(1, bits), attr))
            continue
        if r.random() < 0.08:
            attr = " __attribute__((%s))" % r.choice(["aligned(4)", "aligned(8)", "aligned(16)"])
        out.append("%s %s%d:%d%s" % (t, prefix, i, r.choice([1, r.randint(1, bits), r.randint(1, bits), bits]), attr))
    # GCC does not fill up the last unit if an empty member follows; andoc does.
    while out and "Empty" in out[-1]:
        out.pop()
    return out


def without_quirk(members, attr, pack):
    """The members without what shows a quirk of GCC in Microsoft's layout: it
    ignores the `aligned` of a member right after a bit-field whose last used bit,
    not its unit, ends at such an address. That matters only if the unit itself is
    not aligned (packed or #pragma pack). FIXED has shapes where GCC aligns."""
    if "gcc_struct" in attr or not (pack or "packed" in attr):
        return members
    out, after_bits = [], False
    for t in members:
        out.append(re.sub(r" __attribute__\(\(aligned\(\d+\)\)\)$", "", t) if after_bits else t)
        if "Empty" not in t:   # one that takes no room does not end a unit
            after_bits = Member(t).width > 0
    return out


def initial(r, m):
    """A value of the member m that no compiler narrows."""
    if m.type == "double":
        return "%d.5" % r.randint(1, 99)
    if m.type == "char *":
        return "0"
    bits = m.width if m.width > 0 else BY_NAME[m.type][1]
    v = r.getrandbits(bits)
    if m.signed() and v >> (bits - 1):
        v -= 1 << bits
    if m.type == "bool":
        return "true" if v else "false"
    if m.type == "enum E":
        return "(enum E)%dU" % v
    if v == -(1 << 63):
        return "-0x7fffffffffffffffLL-1"
    return "%d%s" % (v, "LL" if m.signed() else "ULL")


def emit(r, n, cxx, kind, attr, pack, members, base=None, virtual=False):
    ms = [Member(t) for t in members]
    tag = "S%d" % n
    if pack:
        print("#pragma pack(push, %d)" % pack)
    if cxx:
        members = [re.sub(r"^enum E :", "E :", t) for t in members]
    print("%s %s %s%s { %s%s };" % (kind, attr, tag, " : " + base[0] if base else "",
                                   "virtual void f(); " if virtual else "", " ".join(t + ";" for t in members)))
    if pack:
        print("#pragma pack(pop)")
    named = [m for m in ms if m.name]
    all_named = (base[1] if base else []) + named
    print("static void t%d(void) {" % n)
    print('  printf("%s%s %%d %%d", (int)sizeof(%s %s), (int)_Alignof(%s %s));' % (tag, " virtual" if virtual else "", kind, tag, kind, tag))
    if base or virtual:   # never constructed: no vtable, which would need the C++ runtime
        print("  alignas(16) char mem[sizeof(%s)]; %s &x = *(%s *)mem;" % (tag, tag, tag))
    else:
        print("  %s %s x;" % (kind, tag))
    for m in all_named:
        if m.width < 0 and "Empty" not in m.type:
            print('  printf(" %s@%%d", (int)((char *)&x.%s - (char *)&x));' % (m.name, m.name))
    print('  puts("");')
    for m in all_named:
        if m.scalar and (m.width >= 0 or m.type not in ("double", "char *")):
            cast = "(%s)" % m.type
            print("  memset((void *)&x, 0, sizeof x); x.%s = %s-1; show(\"%s\", &x, sizeof x);" % (m.name, cast, m.name))
            print("  memset((void *)&x, 255, sizeof x); x.%s = %s0; show(\"\", &x, sizeof x);" % (m.name, cast))
            if m.type not in ("bool", "enum E"):
                print("  x.%s += 5; x.%s--; show(\"\", &x, sizeof x);" % (m.name, m.name))
    # An aggregate with scalars only is also initialized.
    if not base and not virtual and named and all(m.scalar for m in named):
        inits = named[:1] if kind == "union" else named
        vals = [initial(r, m) for m in inits]
        q = "constexpr" if cxx or all(m.type != "char *" for m in inits) else "const"
        print("  static %s %s i = {%s};" % (kind, tag, ", ".join(vals)))
        print("  static %s %s %s c = {%s};" % (q, kind, tag, ", ".join(vals)))
        print("  volatile int one = 1; %s %s a = {%s}; (void)one;" % (kind, tag, ", ".join(vals)))
        print("  show(\"static\", &i, sizeof i); show(\"constexpr\", &c, sizeof c);")
        for m in inits:
            if m.type in ("double", "char *"):
                continue
            k = "%s long long k = (long long)c.%s;" % (q, m.name) if q == "constexpr" else "long long k = (long long)c.%s;" % m.name
            print('  { %s printf(" %s=%%lld,%%lld,%%lld", (long long)i.%s, (long long)a.%s, k); }' % (k, m.name, m.name, m.name))
        print('  puts("");')
        if kind == "struct":
            print("  %s %s arr[2] = {{%s}, {%s}}; a = arr[one]; show(\"copy\", &a, 0);" % (kind, tag, ", ".join(vals), ", ".join(vals)))
            for m in inits:
                if m.type not in ("double", "char *"):
                    print('  printf(" %%lld", (long long)a.%s);' % m.name)
            print('  puts("");')
    print("}")
    return ms


def main():
    cxx, r, count = sys.argv[1] == "c++", random.Random(int(sys.argv[2])), int(sys.argv[3])
    print("#include <stdio.h>\n#include <string.h>\n#include <stdbool.h>")
    if cxx:
        print("#define _Alignof alignof")
    print("struct Small { char c; short s; };\nenum E { E0, E1, EMAX = 0xffffffffU };")
    if cxx:
        print("struct Empty {};")
    print("""static void show(const char *what, const void *p, size_t n) {
  printf(" %s ", what);
  for (size_t i = 0; i < n; i++)
    printf("%02x", ((const unsigned char *)p)[i]);
  puts("");
}""")
    n = 0
    for kind, attr, pack, text in FIXED:
        emit(r, n, cxx, kind, attr, pack, [t.strip() for t in text.split(";") if t.strip()])
        n += 1
    while n < len(FIXED) + count:
        kind = "union" if r.random() < 0.15 else "struct"
        attr = r.choice([P, GCC, MS, "__attribute__((packed, gcc_struct))"]) if r.random() < 0.25 else ""
        pack = r.choice([1, 2, 4, 8]) if r.random() < 0.15 else 0
        # Left out: bit-fields packed one by one among others (GCC's layout then
        # depends on which have the width of a machine type; FIXED has some), and the
        # tail of a C++ base with a member that is [[no_unique_address]].
        virtual = cxx and kind == "struct" and r.random() < 0.1
        members = without_quirk(random_members(r, "a", kind == "union", cxx), attr, pack)
        ms = emit(r, n, cxx, kind, attr, pack, members, None, virtual)
        n += 1
        if cxx and kind == "struct" and r.random() < 0.3 and not any("Empty" in m.type for m in ms):
            named = [m for m in ms if m.name]
            if r.random() < 0.5:   # packed otherwise than its base
                attr = r.choice(["", P])
                pack = r.choice([0, 1, 2, 4])
            members = without_quirk(random_members(r, "b", False, cxx), attr, pack)
            emit(r, n, cxx, kind, attr, pack, members, ("S%d" % (n - 1), named), False)
            n += 1
    print("int main(void) {\n%s\n}" % "\n".join("  t%d();" % i for i in range(n)))


main()
