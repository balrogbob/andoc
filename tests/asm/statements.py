"""Random C programs whose asm statements have a defined effect.

    python3 statements.py SEED ARCH      ARCH: x86_64 or aarch64

The program prints the values that it computed; every compiler must give the
same ones. An output is written before the inputs are read, so all outputs
are early-clobber operands, and no memory output overlaps an input."""
import random
import sys

SEED, ARCH = int(sys.argv[1]), sys.argv[2]
rnd = random.Random(SEED)
X86 = ARCH == "x86_64"
LONGS, DOUBLES = 8, 5
LETTERS = {"a": "rax", "b": "rbx", "c": "rcx", "d": "rdx", "S": "rsi", "D": "rdi"}
if X86:
    INT_REGS = list(LETTERS.values()) + ["r%d" % i for i in range(8, 16)]
    FP_REGS = ["xmm%d" % i for i in range(16)]
else:
    # x9 is the scratch register of every template, x18 the platform's.
    INT_REGS = ["x%d" % i for i in range(29) if i not in (9, 18)]
    FP_REGS = ["v%d" % i for i in range(32)]
FP = "x" if X86 else "w"
labels = 0


def emit(depth, text):
    print("  " * depth + text)


def long_var():
    return "v%d" % rnd.randrange(LONGS)


def double_var():
    return "d%d" % rnd.randrange(DOUBLES)


def ruin(reg):
    """An instruction that overwrites a clobbered register."""
    if reg.startswith("xmm"):
        return "xorps %%%%%s,%%%%%s" % (reg, reg)
    if X86:
        low = reg + "d" if reg[1].isdigit() else "e" + reg[1:]
        return "xorl %%%%%s,%%%%%s" % (low, low)
    return "movi %s.2d,0" % reg if reg[0] == "v" else "mov %s,99" % reg


class Operand:
    """kind: i an integer register, f a floating point one, m memory, k a constant."""

    def __init__(self, name, value, constraint, kind, small=False, reads=True):
        self.name, self.value, self.constraint = name, value, constraint
        self.kind, self.small, self.reads = kind, small, reads

    def use(self, code=""):
        return "%" + code + "[" + self.name + "]"

    def text(self):
        return '[%s] "%s"(%s)' % (self.name, self.constraint, self.value)


def pick_operands():
    fixed = set()

    def letter():
        free = [c for c, r in LETTERS.items() if r not in fixed]
        if X86 and free and rnd.random() < 0.35:
            c = rnd.choice(free)
            fixed.add(LETTERS[c])
            return c
        return None

    outs, ins, targets = [], [], set()
    for i in range(rnd.randrange(4)):
        name, reads = "o%d" % i, rnd.random() < 0.5
        mark = "+&" if reads else "=&"
        if rnd.random() < 0.2:
            target = double_var()
            op = Operand(name, target, mark + FP, "f", reads=reads)
        else:
            target = rnd.choice([long_var()] * 4 + ["g[%d]" % rnd.randrange(8), "c%d" % rnd.randrange(2),
                                                    "n%d" % rnd.randrange(3), "u%d" % rnd.randrange(2)])
            if target[0] == "v" and rnd.random() < 0.25:
                op = Operand(name, target, "+m", "m")
            else:
                either = X86 and target[0] == "v" and rnd.random() < 0.3
                op = Operand(name, target, mark + ("rm" if either else letter() or "r"), "i",
                             target[0] in "cnu", reads)
        if target not in targets:
            targets.add(target)
            outs.append(op)
    for i in range(rnd.randrange(4)):
        name, r = "i%d" % i, rnd.random()
        if r < 0.2:
            op = Operand(name, double_var(), FP, "f")
        elif r < 0.4:
            op = Operand(name, rnd.choice(["m%d" % rnd.randrange(3), "g[%s & 7]" % long_var()]), "m", "m")
            # The element may be one that an output is stored to.
            if op.value[0] == "g" and any(t[0] == "g" for t in targets):
                op.value = "m0"
        elif r < 0.5:
            constant = "(i64)%d" % (rnd.randrange(-100, 100) if X86 else rnd.randrange(100))
            op = Operand(name, constant, rnd.choice(["i", "ri", "r"] if X86 else ["I", "rI", "r"]), "k")
        else:
            value, small = rnd.choice([(long_var(), False)] * 4 + [
                ("(int)c%d" % rnd.randrange(2), True), ("n%d" % rnd.randrange(3), True),
                ("(int)" + long_var(), True)])
            op = Operand(name, value, letter() or "r", "i", small)
        ins.append(op)
    clobbers = [r for r in rnd.sample(INT_REGS, rnd.choice([0, 0, 1, 2, 4])) if r not in fixed]
    if len(clobbers) + len(outs) + len(ins) > 9:
        clobbers = []
    clobbers += rnd.sample(FP_REGS, rnd.choice([0, 0, 0, 1, 3]))
    return outs, ins, clobbers


def add_x86(o, i):
    """Instructions that add input i to output o."""
    if i.small or o.small:
        value = i.use() if i.kind == "m" else i.use("k")
        return ["addl %s,%s" % (value, o.use("k"))] + ([] if o.small else ["shlq $32," + o.use()])
    if i.kind == "m" and (o.kind == "m" or "m" in o.constraint):
        return ["negq " + o.use()]
    return ["addq %s,%s" % (i.use(), o.use())]


def add_arm(o, i):
    code, value = [], i.use()
    narrow = i.small or o.small
    if i.kind == "m":
        code.append("ldr x9," + i.use())
        value = "w9" if narrow else "x9"
    elif narrow:
        value = i.use("w")
    if o.kind == "m":
        if i.kind == "m":
            return []
        return ["ldr x9," + o.use(), "add %s,%s,%s" % (("w9", "w9") + (value,) if narrow else ("x9", "x9", value)),
                "str x9," + o.use()]
    size = "w" if narrow else ""
    code.append("add %s,%s,%s" % (o.use(size), o.use(size), value))
    if narrow and not o.small:
        code.append("lsl %s,%s,32" % (o.use(), o.use()))
    return code


def asm_statement(depth):
    global labels
    outs, ins, clobbers = pick_operands()
    code = []
    for o in outs:
        if not o.reads and o.kind == "f":
            code.append("xorps %s,%s" % (o.use(), o.use()) if X86 else "movi %%[%s].2d,0" % o.name)
        elif not o.reads:
            value = rnd.randrange(50)
            code.append("mov %s,%d" % (o.use(), value) if not X86 else
                        "movl $%d,%s" % (value, o.use("k")) if o.small else "movq $%d,%s" % (value, o.use()))
    code += [ruin(r) for r in clobbers]
    for o in outs:
        for i in ins:
            if o.kind == "f" and i.kind == "f":
                code.append("addsd %s,%s" % (i.use(), o.use()) if X86 else
                            "fadd %s,%s,%s" % (o.use("d"), o.use("d"), i.use("d")))
            elif o.kind != "f" and i.kind != "f":
                code += add_x86(o, i) if X86 else add_arm(o, i)
    out_text = [o.text() for o in outs]
    listed = clobbers + ["cc"] + ([] if X86 else ["x9"]) + (["memory"] if rnd.random() < 0.3 else [])
    flag = jump = False
    if rnd.random() < 0.15:
        jump = True
        labels += 1
        name = "L%d" % labels
        tested = [i for i in ins if i.kind == "i" and not i.small]
        if not tested:
            code.append(("jmp" if X86 else "b") + " %l[" + name + "]")
        elif X86:
            code.append("testq $1,%s\\n\\tjnz %%l[%s]" % (tested[0].use(), name))
        else:
            code.append("tbnz %s,0,%%l[%s]" % (tested[0].use(), name))
    elif rnd.random() < 0.2:
        flag = True
        if X86:
            code.append(rnd.choice(["stc", "clc"]))
        else:
            code.append(rnd.choice(["cmp xzr,xzr", "cmn xzr,xzr"]))
        out_text.append('"=@cc%s"(flag)' % ("c" if X86 else "cs"))
        listed.remove("cc")
    head = "asm goto" if jump else "asm volatile" if not outs or rnd.random() < 0.4 else "asm"
    sections = ["\\n\\t".join(code).join('""'), ", ".join(out_text), ", ".join(i.text() for i in ins),
                ", ".join(c.join('""') for c in listed)] + ([name] if jump else [])
    emit(depth, "%s(%s);" % (head, " : ".join(sections)))
    if jump:
        emit(depth, "%s += 1000;" % long_var())
        emit(depth - 1, "%s: %s ^= 5;" % (name, long_var()))
    if flag:
        emit(depth, "%s += flag;" % long_var())


def statement(depth, nesting):
    r = rnd.random()
    if r < 0.12:
        emit(depth, "%s = %s %s %s;" % (long_var(), long_var(), rnd.choice("+-*^&|"), long_var()))
    elif r < 0.18:
        emit(depth, "%s = ext(%s, %s);" % (long_var(), long_var(), long_var()))
    elif r < 0.22:
        emit(depth, "%s = %s + %s * 0.5;" % (double_var(), double_var(), double_var()))
    elif r < 0.26:
        emit(depth, "g[%s & 7] ^= %s; m%d ^= %s;" % (long_var(), long_var(), rnd.randrange(3), long_var()))
    elif r < 0.32 and nesting < 2:
        emit(depth, "if (%s > %s) {" % (long_var(), long_var()))
        for _ in range(rnd.randrange(1, 3)):
            statement(depth + 1, nesting + 1)
        emit(depth, "} else {")
        statement(depth + 1, nesting + 1)
        emit(depth, "}")
    elif r < 0.38 and nesting < 2:
        emit(depth, "for (int i%d = 0; i%d < 3; i%d++) {" % ((nesting,) * 3))
        for _ in range(rnd.randrange(1, 4)):
            statement(depth + 1, nesting + 1)
        emit(depth, "}")
    else:
        asm_statement(depth)


def function(number):
    kind = rnd.choice(["", "static inline "]) if number else "__attribute__((noinline)) "
    emit(0, "%si64 f%d(i64 a, i64 b, double x) {" % (kind or "__attribute__((noinline)) ", number))
    starts = ["a", "b", "a + b", "a - b", "a * 7", str(rnd.randrange(99))]
    emit(1, "i64 " + ", ".join("v%d = %s" % (i, rnd.choice(starts)) for i in range(LONGS)) + ";")
    emit(1, "i64 m0 = b, m1 = a * 9, m2 = 77;")
    emit(1, "double " + ", ".join("d%d = %s" % (i, rnd.choice(["x", "x + 1", "2.5", "x * x"]))
                                  for i in range(DOUBLES)) + ";")
    emit(1, "signed char c0 = a, c1 = b; int n0 = a, n1 = b, n2 = 7; unsigned short u0 = a, u1 = 9; int flag = 0;")
    for _ in range(rnd.randrange(4, 12)):
        statement(1, 0)
    if number:
        emit(1, "v0 += f%d(v1, v2 & 63, d0);" % (number - 1))
    total = " + ".join("v%d * %d" % (i, 2 * i + 1) for i in range(LONGS))
    fp = " + ".join("d%d" % i for i in range(DOUBLES))
    emit(1, "return %s + m0 + m1 * 3 + m2 * 5 + c0 + c1 * 2 + n0 + n1 * 3 + n2 + u0 + u1 * 5 + flag +" % total)
    emit(2, "((i64)(%s) & 0xfff);" % fp)
    emit(0, "}")


print("""int printf(const char *, ...);
typedef long long i64;
__attribute__((noinline)) i64 ext(i64 a, i64 b) { return a * 3 + b; }
static i64 g[8];""")
for k in range(3):
    function(k)
print("""int main(void) {
  for (int i = 0; i < 4; i++)
    printf("%lld\\n", f2(i * 7 - 5, i * 3, i + 0.5));
  for (int i = 0; i < 8; i++)
    printf("%lld ", g[i]);
  printf("\\n");
  return 0;
}""")
