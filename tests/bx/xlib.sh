#!/bin/bash
# Real clients on BX: downloads the X.Org client libraries (Ubuntu's source
# archives), builds libXau, libXdmcp, libxcb, libX11, libXext and libXrender
# with andoc for x86_64-windows-posix and with the host compiler, and runs
# tests/bx/xlibdemo.c on both: under Wine on BX and natively on Xvfb. The
# pictures must be the same.
#   tests/bx/xlib.sh [-k]          -k: keep the build of the last run
# Nothing of the downloaded code is part of AndoC. Skips (exit 0) when offline
# or when wine, Xvfb, python3 or a host compiler is missing.
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
OUT=${OUT:-$root/tests/out/bx-xlib}
HOSTCC=${HOSTCC:-cc}
JOBS=${JOBS:-8}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$root}
POOL=${POOL:-https://archive.ubuntu.com/ubuntu/pool}
skip() { echo "xlib: skipped ($1)"; exit 0; }
die() { echo "xlib: FAIL: $1"; exit 1; }
for t in curl python3 Xvfb tar sha256sum "$HOSTCC"; do command -v "$t" >/dev/null || skip "no $t"; done
[ -n "$WINE" ] || command -v wine64 >/dev/null || [ -x /usr/lib/wine/wine64 ] || skip "no wine64"
[ "$1" = -k ] || rm -rf "$OUT/src" "$OUT/win" "$OUT/host"
mkdir -p "$OUT/dl" "$OUT/src" || exit 1

# ---- sources ----
while read -r name sum path; do
  f=$OUT/dl/${path##*/}
  if ! echo "$sum  $f" | sha256sum -c --status 2>/dev/null; then
    curl -fsS -m 120 -o "$f" "$POOL/$path" 2>"$OUT/dl/err" || skip "cannot download ${path##*/}"
    echo "$sum  $f" | sha256sum -c --status || { rm -f "$f"; die "${path##*/} has the wrong SHA-256"; }
  fi
  [ -d "$OUT/src/$name" ] && continue
  mkdir -p "$OUT/src/$name" && tar xzf "$f" -C "$OUT/src/$name" --strip-components=1 --no-same-owner || die "cannot unpack $f"
done <<'EOF'
xorgproto c791aad9b5847781175388ebe2de85cb5f024f8dabf526d5d699c4f942660cc3 main/x/xorgproto/xorgproto_2023.2.orig.tar.gz
xtrans 48ed850ce772fef1b44ca23639b0a57e38884045ed2cbb18ab137ef33ec713f9 main/x/xtrans/xtrans_1.4.0.orig.tar.gz
xcbproto 392d3c9690f8c8202a68fdb89c16fd55159ab8d65000a6da213f4a1576e97a16 universe/x/xcb-proto/xcb-proto_1.17.0.orig.tar.gz
libxau 1f123d8304b082ad63a9e89376400a3b1d4c29e67e3ea07b3f659cccca690eea main/libx/libxau/libxau_1.0.9.orig.tar.gz
libxdmcp 2ef9653d32e09d1bf1b837d0e0311024979653fe755ad3aaada8db1aa6ea180c main/libx/libxdmcp/libxdmcp_1.1.3.orig.tar.gz
libxcb 2c69287424c9e2128cb47ffe92171e10417041ec2963bceafb65cb3fcf8f0b85 main/libx/libxcb/libxcb_1.17.0.orig.tar.gz
libx11 793ebebf569f12c864b77401798d38814b51790fce206e01a431e5feb982e20b main/libx/libx11/libx11_1.8.7.orig.tar.gz
libxext 8ef0789f282826661ff40a8eef22430378516ac580167da35cc948be9041aac1 main/libx/libxext/libxext_1.3.4.orig.tar.gz
libxrender 770527cce42500790433df84ec3521e8bf095dfe5079454a92236494ab296adf main/libx/libxrender/libxrender_0.9.10.orig.tar.gz
EOF

# ---- generated files, the same for both builds ----
S=$OUT/src G=$OUT/src/gen
mkdir -p "$G/xcb" "$G/X11"
XCB="xproto bigreq xc_misc render shm shape xfixes damage randr xinerama sync xkb"
(cd "$G/xcb" && for x in $XCB; do
  python3 -I "$S/libxcb/src/c_client.py" -c libxcb -l "X Version 11" -s 3 -p "$S/xcbproto" "$S/xcbproto/src/$x.xml" || exit 1
done) > "$OUT/gen.log" 2>&1 || die "c_client.py (see $OUT/gen.log)"
cp "$S/libxcb/src/xcb.h" "$S/libxcb/src/xcbext.h" "$G/xcb/"
K=$S/xorgproto/include/X11
"$HOSTCC" -w -I"$S/xorgproto/include" -o "$G/makekeys" "$S/libx11/src/util/makekeys.c" &&
  "$G/makekeys" "$K/keysymdef.h" "$K/XF86keysym.h" "$K/Sunkeysym.h" "$K/DECkeysym.h" "$K/HPkeysym.h" > "$G/ks_tables.h" ||
  die "makekeys"
printf '#define XTHREADS 1\n#define XUSE_MTSAFE_API 1\n' > "$G/X11/XlibConf.h"
sed 's/@USE_FDS_BITS@/fds_bits/' "$K/Xpoll.h.in" > "$G/X11/Xpoll.h"
cat > "$G/config.h" <<'EOF'
/* what configure would find on a current POSIX system */
#define _GNU_SOURCE 1
#define HAVE_CONFIG_H 1
#define HAVE_DLFCN_H 1
#define HAVE_FCNTL_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_UNISTD_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SENDMSG 1
#define HAVE_DECL_SENDMSG 1
#define USE_POLL 1
#define HAVE_HASXDMAUTH 1
#define HASXDMAUTH 1
#define IOV_MAX 16
#define XCB_QUEUE_BUFFER_SIZE 16384
#define HAVE_STRTOL 1
#define HAVE_REALLOCARRAY 1
#define HAVE_ARC4RANDOM_BUF 1
#define HASGETRESUID 1
#define HAS_SHM 1
#define XTHREADS 1
#define XUSE_MTSAFE_API 1
#define USE_THREAD_SAFETY_CONSTRUCTOR 1
#define XCMS 1
#define XLOCALE 1
#define XKB 1
#define UNIXCONN 1
#define TCPCONN 1
#define PACKAGE "xlib"
#define PACKAGE_STRING "xlib"
#define VERSION "0"
#define XCMSDIR "/usr/share/X11"
#define XLOCALEDIR "/usr/share/X11/locale"
#define XLOCALEDATADIR "/usr/share/X11/locale"
#define XLOCALELIBDIR "/usr/lib/X11/locale"
#define XERRORDB "/usr/share/X11/XErrorDB"
#define XKEYSYMDB "/usr/share/X11/XKeysymDB"
EOF

# ---- the two builds ----
srcs() {
  (cd "$S/libxau" && ls Au*.c | grep -v Autest | sed "s|^|$S/libxau/|")
  ls "$S"/libxdmcp/{Array,Fill,Flush,Key,Read,Unwrap,Wrap,Wraphelp,Write}.c
  ls "$S"/libxcb/src/*.c "$G"/xcb/*.c
  ls "$S"/libx11/src/*.c "$S"/libx11/src/xcms/*.c "$S"/libx11/src/xkb/*.c "$S"/libx11/src/xlibi18n/*.c \
    "$S"/libx11/modules/{im/ximcp,lc/Utf8,lc/def,lc/gen,om/generic}/*.c |
    grep -v '/os2Stubs\.c$\|/reallocarray\.c$\|/XlcDL\.c$\|/XlcSL\.c$'
  ls "$S"/libxext/src/*.c "$S"/libxrender/src/*.c
}
INC="-include $G/config.h -I$G -I$G/xcb -I$G/X11"
for d in libxcb/src libx11/{include,include/X11,src,src/xcms,src/xkb,src/xlibi18n,modules/{im/ximcp,lc/gen,om/generic}} \
  libxext/include{,/X11/extensions} libxrender/include{,/X11/extensions} libxau/include libxdmcp/include xorgproto/include; do
  INC="$INC -I$S/$d"
done
export INC
mkdir -p "$G/X11/Xtrans"
cp "$S"/xtrans/*.[ch] "$G/X11/Xtrans/"
one() {
  o=$D/$(echo "${1#"$S"/}" | tr / _); o=${o%.c}.o
  [ "$o" -nt "$1" ] && [ "$o" -nt "$NEWER" ] && exit 0
  case $1 in "$S"/libx11/modules/im/ximcp/*) x="-DXIM_t -DTRANS_CLIENT" ;; "$S"/libx11/src/*/*) x= ;; "$S"/libx11/src/*) x="-DX11_t -DTRANS_CLIENT" ;; *) x= ;; esac
  $CCX $INC $x -c "$1" -o "$o" > "${o%.o}.log" 2>&1 || { echo "FAILED $1"; exit 1; }
}
export -f one
export S
build() {   # build DIR COMPILER...
  export D=$OUT/$1 NEWER=$2; shift
  export CCX="$*"
  mkdir -p "$D"
  srcs | xargs -P "$JOBS" -I{} bash -c 'one {}' > "$D/failed"
  if [ -s "$D/failed" ]; then
    head -20 "$D/failed"
    die "$(wc -l < "$D/failed") files do not compile (logs in $D)"
  fi
  $CCX $INC -o "$D/xlibdemo$EXT" "$here/xlibdemo.c" "$D"/*.o -lm $LIBS > "$D/link.log" 2>&1 || { head "$D/link.log"; die "link (see $D/link.log)"; }
}
EXT=.exe LIBS= build win "$root/andoc" --target=x86_64-windows-posix -O2
EXT= LIBS=-lpthread build host "$(command -v "$HOSTCC")" -O1 -w

# ---- run ----
pick() { n=$1; while [ -e "/tmp/.X11-unix/X$n" ] || [ -e "/tmp/.X$n-lock" ]; do n=$((n + 1)); done; echo "$n"; }
A=$(pick 181)
Xvfb ":$A" -screen 0 1280x1024x24 -nolisten tcp -noreset >/dev/null 2>&1 & xa=$!
trap 'kill $xa 2>/dev/null' EXIT
i=0; while [ ! -S "/tmp/.X11-unix/X$A" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
fail=0
DISPLAY=:$A timeout 60 "$OUT/host/xlibdemo" "$OUT/host.ppm" > "$OUT/host.txt" 2>&1 || { echo "xlib: native run failed"; cat "$OUT/host.txt"; fail=1; }
DISPLAY=:$A timeout 60 "$root/tests/win/wine.sh" "$OUT/win/xlibdemo.exe" "$OUT/win.ppm" > "$OUT/win.txt" 2>&1 || { echo "xlib: run on BX failed"; cat "$OUT/win.txt"; fail=1; }
[ $fail = 0 ] || die "see above"
grep -v '^server' "$OUT/host.txt" > "$OUT/host.cmp"
grep -v '^server' "$OUT/win.txt" | tr -d '\r' > "$OUT/win.cmp"
diff "$OUT/host.cmp" "$OUT/win.cmp" || { echo "xlib: the outputs differ"; fail=1; }
"$OUT/host/xlibdemo" --compare "$OUT/host.ppm" "$OUT/win.ppm" || fail=1
[ $fail = 0 ] || die "BX and the native run differ"
echo "xlib: OK ($(srcs | wc -l) library files built with andoc)"
