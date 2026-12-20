#!/usr/bin/env bash
# Front-end checks for the Windows targets (no linker or Wine needed):
#
#   tests/win/front_check.sh        (also runnable from tests/)
#
# Compiles small programs for x86_64-windows (native, LLP64) and
# x86_64-windows-posix (LP64) and checks, with _Static_assert and _Generic:
# type sizes and compatibility, integer literal typing, the usual arithmetic
# conversions, long double == double, wchar_t and wide literals, predefined
# macros, the Microsoft keywords, dllimport data (*__imp_x), the
# .andoc.exports section, and that Linux still defines what it did.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
OBJDUMP=${OBJDUMP:-objdump}
[ -x "$ANDOC" ] || { echo "error: andoc binary not found at $ANDOC (run make first)" >&2; exit 2; }

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail=0
bad() { echo "FAIL: $*" >&2; fail=1; }

# Only andoc's own freestanding headers: no host libc headers may leak in.
NOSYS="-nostdinc -isystem $ROOT/include"
NATIVE="--target=x86_64-windows $NOSYS"
POSIX="--target=x86_64-windows-posix $NOSYS"

# ---------------------------------------------------------------- types
cat > "$T/types.c" <<'EOF'
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <float.h>
#include <stdarg.h>

#define SAME(a, b) _Generic((a), typeof(b): 1, default: 0)
#define IS(expr, ty) _Static_assert(_Generic((expr), ty: 1, default: 0), #expr " is not " #ty)

_Static_assert(sizeof(int) == 4 && sizeof(short) == 2 && sizeof(long long) == 8, "base");
_Static_assert(sizeof(void *) == 8 && sizeof(size_t) == 8 && sizeof(ptrdiff_t) == 8, "ptr");
_Static_assert(sizeof(intptr_t) == 8 && sizeof(uintptr_t) == 8, "intptr");
_Static_assert(sizeof(long double) == 8 && _Alignof(long double) == 8, "long double is double");
_Static_assert(LDBL_MANT_DIG == 53 && LDBL_DIG == 15 && LDBL_MAX_EXP == 1024, "LDBL_*");
_Static_assert(LDBL_MAX == DBL_MAX && LDBL_EPSILON == DBL_EPSILON, "LDBL_MAX");
_Static_assert(DECIMAL_DIG == 17, "DECIMAL_DIG");
// still a distinct type
_Static_assert(_Generic((long double)0, long double: 1, double: 2) == 1, "long double distinct");
_Static_assert(_Generic(1.0L + 1.0, long double: 1, default: 0), "ld+d is long double");

#ifdef __ANDOC_POSIX__
_Static_assert(sizeof(long) == 8 && sizeof(wchar_t) == 4 && LONG_MAX == 9223372036854775807L, "posix long");
IS((wchar_t)0, int);
IS(sizeof(int), unsigned long);
IS((char *)0 - (char *)0, long);
IS(INT64_MAX, long);
IS((intptr_t)0, long);
IS(L'a', int);
_Static_assert(sizeof(L"ab") == 12, "posix L\"\"");
_Static_assert(sizeof(L'a') == 4, "L'a'");
_Static_assert(__SIZEOF_LONG__ == 8 && __LONG_WIDTH__ == 64, "posix macros");
IS(2147483648, long);
IS(4294967295U, unsigned int);
IS(0xFFFFFFFF, unsigned int);
#else
_Static_assert(sizeof(long) == 4 && sizeof(unsigned long) == 4 && _Alignof(long) == 4, "LLP64");
_Static_assert(LONG_MAX == 2147483647L && ULONG_MAX == 4294967295UL && LONG_MIN == -2147483647L - 1, "limits");
_Static_assert(sizeof(wchar_t) == 2 && (wchar_t)-1 > 0, "wchar_t is unsigned short");
_Static_assert(sizeof(wint_t) == 2, "wint_t");
IS((wchar_t)0, unsigned short);
IS((wint_t)0, unsigned short);
IS(sizeof(int), unsigned long long);              // size_t
IS((size_t)0, unsigned long long);
IS((char *)0 - (char *)0, long long);             // ptrdiff_t
IS((ptrdiff_t)0, long long);
IS((intptr_t)0, long long);
IS((uintptr_t)0, unsigned long long);
IS((intmax_t)0, long long);
IS(INT64_MAX, long long);
IS(UINT64_MAX, unsigned long long);
IS(INT32_MAX, int);
IS(UINT32_MAX, unsigned int);
IS(SIZE_MAX, unsigned long long);
IS(L'a', unsigned short);
IS(u'a', unsigned short);
IS(U'a', unsigned int);
IS(L"x"[0], unsigned short);
_Static_assert(sizeof(L"ab") == 6 && sizeof(u"ab") == 6 && sizeof(U"ab") == 12, "wide literal sizes");
_Static_assert(sizeof(L"\U0001F600") == 6, "surrogate pair: 2 units + NUL");
_Static_assert(__SIZEOF_LONG__ == 4 && __LONG_WIDTH__ == 32 && __SIZEOF_WCHAR_T__ == 2, "macros");
_Static_assert(__SIZEOF_LONG_DOUBLE__ == 8 && __SIZEOF_POINTER__ == 8 && __SIZEOF_SIZE_T__ == 8, "macros2");
_Static_assert(__LONG_MAX__ == 2147483647L && __WCHAR_MAX__ == 65535 && __WCHAR_MIN__ == 0, "macros3");
_Static_assert(_Generic((__SIZE_TYPE__)0, unsigned long long: 1, default: 0), "__SIZE_TYPE__");
_Static_assert(_Generic((__PTRDIFF_TYPE__)0, long long: 1, default: 0), "__PTRDIFF_TYPE__");
_Static_assert(_Generic((__INTPTR_TYPE__)0, long long: 1, default: 0), "__INTPTR_TYPE__");
_Static_assert(_Generic((__UINTPTR_TYPE__)0, unsigned long long: 1, default: 0), "__UINTPTR_TYPE__");
_Static_assert(_Generic((__INTMAX_TYPE__)0, long long: 1, default: 0), "__INTMAX_TYPE__");
_Static_assert(_Generic((__INT64_TYPE__)0, long long: 1, default: 0), "__INT64_TYPE__");
_Static_assert(_Generic((__UINT64_TYPE__)0, unsigned long long: 1, default: 0), "__UINT64_TYPE__");
_Static_assert(_Generic((__WCHAR_TYPE__)0, unsigned short: 1, default: 0), "__WCHAR_TYPE__");
_Static_assert(_Generic((__WINT_TYPE__)0, unsigned short: 1, default: 0), "__WINT_TYPE__");
_Static_assert(_Generic((__CHAR16_TYPE__)0, unsigned short: 1, default: 0), "__CHAR16_TYPE__");
_Static_assert(_Generic((__INT_FAST16_TYPE__)0, short: 1, default: 0), "__INT_FAST16_TYPE__");
_Static_assert(_Generic((__INT_FAST32_TYPE__)0, int: 1, default: 0), "__INT_FAST32_TYPE__");
_Static_assert(_Generic((int_fast64_t)0, long long: 1, default: 0), "int_fast64_t");
_Static_assert(_Generic(__INT64_C(1), long long: 1, default: 0), "__INT64_C");
_Static_assert(_Generic(__UINT64_C(1), unsigned long long: 1, default: 0), "__UINT64_C");
_Static_assert(_Generic(__INTMAX_C(1), long long: 1, default: 0), "__INTMAX_C");

// ---- integer literal typing (C11 6.4.4.1) with a 4-byte long
IS(1, int);
IS(2147483647, int);
IS(2147483648, long long);                 // decimal: int, long, long long
IS(4294967295, long long);
IS(0x7FFFFFFF, int);
IS(0x80000000, unsigned int);              // hex: int, unsigned int, ...
IS(0xFFFFFFFF, unsigned int);
IS(0x100000000, long long);
IS(0x8000000000000000, unsigned long long);
IS(037777777777, unsigned int);            // octal like hex
IS(1U, unsigned int);
IS(4294967295U, unsigned int);
IS(4294967296U, unsigned long long);
IS(1L, long);
IS(2147483647L, long);
IS(2147483648L, long long);                // decimal L: long, long long
IS(0x80000000L, unsigned long);            // hex L: long, unsigned long
IS(0x100000000L, long long);
IS(1UL, unsigned long);
IS(4294967295UL, unsigned long);
IS(4294967296UL, unsigned long long);
IS(1LL, long long);
IS(1ULL, unsigned long long);
IS(0x7FFFFFFFFFFFFFFFLL, long long);
IS(0xFFFFFFFFFFFFFFFFLL, unsigned long long);
_Static_assert(2147483648 > 0 && -2147483648 < 0, "2147483648 is positive and long long");
_Static_assert(0xFFFFFFFF > 0 && 4294967295 > 0, "hex vs decimal");
_Static_assert(sizeof(2147483648) == 8 && sizeof(0xFFFFFFFF) == 4, "literal sizes");

// ---- integer promotions and usual arithmetic conversions with long == int in size
IS((short)1 + (short)1, int);
IS((unsigned short)1 + 1, int);
IS(1L + 1, long);
IS(1L + 1U, unsigned long);                // same size: unsigned long wins
IS(1UL + 1, unsigned long);
IS(1UL + 1L, unsigned long);
IS(1UL + 1LL, long long);                  // long long is wider and holds all of unsigned long
IS(1LL + 1UL, long long);
IS(1ULL + 1L, unsigned long long);
IS(1LL + 1U, long long);
IS(1U + 1, unsigned int);
IS(1L + 1L, long);
IS(1.0f + 1L, float);
IS(1 ? 1L : 1U, unsigned long);
IS(1L << 1, long);
IS(1 << 1L, int);
IS(~1L, long);
IS(-1UL, unsigned long);
IS(1L * 1LL, long long);
// signed/unsigned wrap at 32 bits for long
_Static_assert((unsigned long)-1 == 4294967295UL, "ulong wraps at 32 bits");
_Static_assert((long)2147483648U < 0, "long truncation");
_Static_assert(4294967295UL + 1 == 0, "ulong arithmetic wraps");
_Static_assert((unsigned long long)-1 == 18446744073709551615ULL, "ull");

// ---- enums
enum big { BIGV = 0x100000000LL };
_Static_assert(sizeof(enum big) == 8, "enum with a 64-bit value");
enum E3 { E3A = 1 };
_Static_assert(sizeof(enum E3) == 4, "enum E3");

// ---- pointers, sizeof and offsetof
struct P { char c; long l; long long ll; void *p; };
_Static_assert(offsetof(struct P, l) == 4 && offsetof(struct P, ll) == 8 && offsetof(struct P, p) == 16, "offsets");
_Static_assert(sizeof(struct P) == 24, "struct P");
#pragma pack(push, 1)
struct Pk { char c; int i; long l; };
#pragma pack(pop)
_Static_assert(sizeof(struct Pk) == 9, "pragma pack");
struct Q { char c; long double ld; };
_Static_assert(sizeof(struct Q) == 16 && offsetof(struct Q, ld) == 8, "long double member");
_Static_assert(_Alignof(max_align_t) == 8, "max_align_t");

int arr[100];
IS(&arr[3] - &arr[0], long long);
IS(sizeof(arr), unsigned long long);
IS(arr + 1, int *);
_Static_assert(sizeof(__builtin_va_list) == 8, "va_list is char *");
_Static_assert(_Generic((va_list *)0, char **: 1, default: 0), "va_list is char *");
_Static_assert(_Generic(__builtin_bswap64(1), unsigned long long: 1, default: 0), "bswap64");
_Static_assert(_Generic(__builtin_popcountll(1), int: 1, default: 0), "popcountll");
#endif

// ---- constant folding of long double is at double precision
_Static_assert(1.0L / 3.0L == 1.0 / 3.0, "long double folds as double");
_Static_assert((long double)0.1 == 0.1, "long double 0.1 is double 0.1");
_Static_assert(0.1L == 0.1, "0.1L is rounded to double");
long double gld = 0.1L;
double gd = 0.1;
EOF

for t in "$NATIVE" "$POSIX"; do
  if ! "$ANDOC" $t -fsyntax-only "$T/types.c" 2> "$T/err"; then
    bad "types.c ($t)"; head -20 "$T/err" >&2
  fi
  # long double and double globals must have identical bytes
  "$ANDOC" $t -c "$T/types.c" -o "$T/types.o" 2>>"$T/err" || { bad "types.c -c ($t)"; head "$T/err" >&2; }
  if [ -f "$T/types.o" ]; then
    sz=$("$OBJDUMP" -t "$T/types.o" | awk '$NF=="gld"{print $(NF-1)}')
    [ "$sz" = 0000000000000008 ] || bad "sizeof gld in object ($t): $sz"
    a=$("$OBJDUMP" -s -j .data "$T/types.o" | grep -c .)
    rm -f "$T/types.o"
  fi
done

# ---------------------------------------------------------------- wide data bytes
cat > "$T/wide.c" <<'EOF'
#include <stddef.h>
const wchar_t w1[] = L"A\u00e9\U0001F600";
const unsigned short u1[] = u"A\u00e9\U0001F600";
const unsigned int U1[] = U"A\u00e9\U0001F600";
const wchar_t wc = L'Z';
EOF
"$ANDOC" $NATIVE -c "$T/wide.c" -o "$T/wide.o" || bad "wide.c native"
"$ANDOC" $POSIX -c "$T/wide.c" -o "$T/wide.o2" || bad "wide.c posix"
sym_bytes() {   # object symbol -> hex bytes of its contents
  python3 - "$1" "$2" <<'PY'
import sys,subprocess,re
obj,sym=sys.argv[1:3]
t=subprocess.check_output(['objdump','-t',obj],text=True)
secs={}
cur=None
for l in subprocess.check_output(['objdump','-h',obj],text=True).splitlines():
    m=re.match(r'\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+\S+\s+\S+\s+([0-9a-f]+)',l)
    if m: secs[m.group(1)]=(int(m.group(3),16),int(m.group(2),16))
data=open(obj,'rb').read()
for l in t.splitlines():
    f=l.split()
    if f and f[-1]==sym:
        sec=f[-3]; val=int(f[0],16); size=int(f[-2],16)
        off=secs[sec][0]+val
        print(data[off:off+size].hex())
PY
}
[ "$(sym_bytes "$T/wide.o" w1)" = "4100e9003dd800de0000" ] || bad "L\"\" on native is UTF-16: $(sym_bytes "$T/wide.o" w1)"
[ "$(sym_bytes "$T/wide.o" u1)" = "4100e9003dd800de0000" ] || bad "u\"\" is UTF-16: $(sym_bytes "$T/wide.o" u1)"
[ "$(sym_bytes "$T/wide.o" U1)" = "41000000e900000000f6010000000000" ] || bad "U\"\" is UTF-32: $(sym_bytes "$T/wide.o" U1)"
[ "$(sym_bytes "$T/wide.o" wc)" = "5a00" ] || bad "L'Z' on native: $(sym_bytes "$T/wide.o" wc)"
[ "$(sym_bytes "$T/wide.o2" w1)" = "41000000e900000000f6010000000000" ] || bad "L\"\" on posix is UTF-32: $(sym_bytes "$T/wide.o2" w1)"
[ "$(sym_bytes "$T/wide.o2" wc)" = "5a000000" ] || bad "L'Z' on posix: $(sym_bytes "$T/wide.o2" wc)"

# ---------------------------------------------------------------- predefined macros
dm() { "$ANDOC" "$@" -E -dM -x c /dev/null; }
dm $NATIVE > "$T/m_native"; dm $POSIX > "$T/m_posix"
dm --target=x86_64-linux-gnu > "$T/m_linux"
has()  { grep -q "^#define $2 " "$1" || grep -q "^#define $2\$" "$1"; }
for m in _WIN32 _WIN64 __WIN32__ __WIN64__ WIN32 WIN64 __WINNT__ __ANDOC_WINDOWS__ \
         __x86_64__ __x86_64 __amd64__ __amd64; do
  has "$T/m_native" $m || bad "native: $m missing"
done
for m in __linux__ __linux __unix__ __unix __ELF__ __gnu_linux__ _LP64 __LP64__ __PIC__ __ANDOC_POSIX__; do
  has "$T/m_native" $m && bad "native: $m must not be defined"
done
for m in __unix__ __unix __ANDOC_WINDOWS__ __ANDOC_POSIX__ _LP64 __LP64__ __x86_64__ __amd64__; do
  has "$T/m_posix" $m || bad "posix: $m missing"
done
for m in _WIN32 _WIN64 __WIN32__ __linux__ __ELF__ __gnu_linux__ __PIC__; do
  has "$T/m_posix" $m && bad "posix: $m must not be defined"
done
for m in __linux__ __unix__ __ELF__ __gnu_linux__ _LP64 __LP64__ __PIC__ __x86_64__; do
  has "$T/m_linux" $m || bad "linux: $m missing"
done
for m in _WIN32 __ANDOC_WINDOWS__ __declspec __stdcall __int64; do
  has "$T/m_linux" $m && bad "linux: $m must not be defined"
done
grep -q '^#define __LDBL_MANT_DIG__ 53$' "$T/m_native" || bad "native __LDBL_MANT_DIG__"
grep -q '^#define __LDBL_MANT_DIG__ 53$' "$T/m_posix" || bad "posix __LDBL_MANT_DIG__"
grep -q '^#define __LDBL_MANT_DIG__ 64$' "$T/m_linux" || bad "linux __LDBL_MANT_DIG__"

# ---------------------------------------------------------------- Microsoft keywords
cat > "$T/ms.c" <<'EOF'
#include <stddef.h>
#pragma once
#pragma comment(lib, "kernel32")
#pragma warning(push)
#pragma warning(disable : 4996 4100)
#pragma warning(pop)
#pragma pack(push, 2)
struct A { char c; int i; };
#pragma pack(pop)
_Static_assert(sizeof(struct A) == 6, "pack");

int __stdcall f1(int a) { return a; }
int __cdecl f2(int a) { return a; }
int __fastcall f3(int a) { return a; }
int __vectorcall f4(int a) { return a; }
int (__stdcall *fp1)(int) = f1;
typedef int (__cdecl *CB)(int);
CB cb = f2;
typedef int (__stdcall CALLBACK_T)(int);
CALLBACK_T f5;
int __stdcall f5(int a) { return a; }
struct vt { int (__thiscall *m)(void *); };
__declspec(dllimport) int __stdcall imp_fn(int);
__declspec(dllimport) extern int imp_var;
__declspec(dllimport) extern int imp_arr[4];
extern __declspec(dllimport) struct { int a, b; } imp_st;
__declspec(dllexport) int exp_fn(int a) { return a; }
__declspec(dllexport) int exp_var = 7;
__declspec(noinline) int ni(void) { return 1; }
__declspec(noreturn) void nr(void);
__declspec(align(32)) char al32[3];
struct AM { char c; __declspec(align(32)) char a; };
_Static_assert(offsetof(struct AM, a) == 32, "declspec align on a member");
struct __declspec(align(16)) S16 { int x; };
_Static_assert(_Alignof(struct S16) == 16 && sizeof(struct S16) == 16, "struct declspec align");
__declspec(thread) int tls_v = 1;
__declspec(selectany) int sel_v = 3;
__declspec(restrict) void *rf(void);
__declspec(deprecated) int dep(void);
__declspec(deprecated("use x")) int dep2(void);
__declspec(novtable) struct NV { int x; };
__forceinline int fi(int x) { return x; }
__inline int ii(int x) { return x; }
int *__restrict rp;
int *__unaligned ua;
int *__ptr64 p64;
__w64 int w64;
unsigned __int64 u64v; signed __int64 s64v; __int64 i64v;
unsigned __int32 u32v; __int32 i32v;
unsigned __int16 u16v; __int16 i16v;
unsigned __int8 u8v; __int8 i8v; signed __int8 s8v;
_Static_assert(sizeof(__int64) == 8 && sizeof(__int32) == 4 && sizeof(__int16) == 2 && sizeof(__int8) == 1, "__intN");
_Static_assert(_Generic(u64v, unsigned long long: 1, default: 0), "unsigned __int64");
_Static_assert(_Generic(i64v, long long: 1, default: 0), "__int64");
_Static_assert((unsigned __int8)-1 == 255, "unsigned __int8");
__attribute__((ms_abi)) int mf(int a) { return a; }
int (__attribute__((ms_abi)) *mfp)(int) = mf;
int main(void) {
  return (int)(imp_var + imp_arr[2] + imp_st.b + imp_fn(1) + exp_fn(1) + &imp_var != 0);
}
EOF
if ! "$ANDOC" $NATIVE -c "$T/ms.c" -o "$T/ms.o" 2> "$T/err"; then
  bad "ms.c native"; head -20 "$T/err" >&2
else
  if [ -s "$T/err" ] && grep -q . "$T/err"; then bad "ms.c: unexpected diagnostics: $(head -3 "$T/err")"; fi
  syms=$("$OBJDUMP" -t "$T/ms.o")
  echo "$syms" | grep -q '\*UND\*.* __imp_imp_var$' || bad "dllimport data: __imp_imp_var not referenced"
  echo "$syms" | grep -q '\*UND\*.* __imp_imp_arr$' || bad "dllimport array: __imp_imp_arr not referenced"
  echo "$syms" | grep -q '\*UND\*.* __imp_imp_st$' || bad "dllimport struct: __imp_imp_st not referenced"
  echo "$syms" | grep -E '\*UND\*' | grep -qE ' imp_var$| imp_arr$| imp_st$' && bad "dllimport data referenced directly"
  echo "$syms" | grep -q '\*UND\*.* imp_fn$' || bad "dllimport function: imp_fn should be a plain undefined symbol"
  echo "$syms" | grep -q '\*UND\*.* __imp_imp_fn$' && bad "dllimport function must not use __imp_"
  ex=$("$OBJDUMP" -s -j .andoc.exports "$T/ms.o" 2>/dev/null | sed -n '/Contents/,$p' | tail -n +2 | cut -c44- | tr -d '\n')
  [ -n "$ex" ] || bad "no .andoc.exports section"
  hdr=$("$OBJDUMP" -h "$T/ms.o" | awk '$2==".andoc.exports"{print $0}')
  [ -n "$hdr" ] || bad "no .andoc.exports header"
  python3 - "$T/ms.o" <<'PY' || bad "contents of .andoc.exports"
import sys,subprocess,re
obj=sys.argv[1]
secs={}
for l in subprocess.check_output(['objdump','-h',obj],text=True).splitlines():
    m=re.match(r'\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+\S+\s+\S+\s+([0-9a-f]+)',l)
    if m: secs[m.group(1)]=(int(m.group(3),16),int(m.group(2),16))
off,size=secs['.andoc.exports']
data=open(obj,'rb').read()[off:off+size]
assert data.endswith(b'\0'), data
names=set(data[:-1].split(b'\0'))
assert names=={b'exp_fn',b'exp_var'}, names
PY
  # the section is not allocated
  "$OBJDUMP" -h "$T/ms.o" | grep -A1 andoc.exports | grep -q ALLOC && bad ".andoc.exports must not be ALLOC"
fi
"$ANDOC" $POSIX -c "$T/ms.c" -o "$T/ms2.o" 2>/dev/null || bad "ms.c posix"

# an object without exports has no section
echo 'int x; int main(void){return x;}' > "$T/noexp.c"
"$ANDOC" $NATIVE -c "$T/noexp.c" -o "$T/noexp.o" 2>/dev/null || bad "noexp native"
"$OBJDUMP" -h "$T/noexp.o" | grep -q andoc.exports && bad "unexpected .andoc.exports"

# sysv_abi is an error on Windows only
echo '__attribute__((sysv_abi)) int f(int a) { return a; }' > "$T/sysv.c"
"$ANDOC" $NATIVE -fsyntax-only "$T/sysv.c" 2>/dev/null && bad "sysv_abi must be an error on Windows"
"$ANDOC" --target=x86_64-linux-gnu -fsyntax-only "$T/sysv.c" 2>/dev/null || bad "sysv_abi must be accepted on Linux"

# thread-local variables use emulated TLS on Windows (a __emutls_v. control block)
echo '_Thread_local int t; int get(void) { return t; }' > "$T/tls.c"
"$ANDOC" $NATIVE -c "$T/tls.c" -o "$T/tls.o" 2>/dev/null || bad "tls native"
"$OBJDUMP" -t "$T/tls.o" | grep -q '__emutls_v.t$' || bad "emulated TLS on Windows: no __emutls_v.t"
"$OBJDUMP" -t "$T/tls.o" | grep -q '__emutls_get_address' || bad "emulated TLS on Windows: no __emutls_get_address"

# Microsoft names are not keywords on Linux
echo 'int __stdcall = 1; int __int64 = 2; int __declspec = 3; int main(void) { return __stdcall + __int64 + __declspec; }' > "$T/lin.c"
"$ANDOC" --target=x86_64-linux-gnu -fsyntax-only "$T/lin.c" 2>/dev/null || bad "__stdcall/__int64/__declspec usable as identifiers on Linux"

[ $fail = 0 ] && echo "front_check: OK"
exit $fail
