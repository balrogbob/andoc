#!/bin/sh
# Tests BX, the built-in X server of the POSIX layer: tests/bx/run.sh
# (prints "bx: OK")
#
# Wine needs a display of its own for the Win32 windows BX creates, so the
# script starts a private Xvfb (A) and runs the X client programs of
# tests/bx, built with andoc --target=x86_64-windows-posix, under Wine
# (tests/win/wine.sh) with DISPLAY pointing at it. Inside the program the
# display's socket is not an emulated socket file, so the connection goes to
# BX in the same process, not to Xvfb.
#
#   proto.c   protocol checks, both byte orders ('l' and 'B')
#   ext.c     the extensions other than RENDER
#   render.c  RENDER: replies, errors, and about 700 small scenes
#   look.c    a shaped window with an ARGB cursor, inspected from outside
#   stress.c  robustness: many clients, garbage, unread replies, threads
#   font.c    core fonts: what a font's description says is what is drawn
#   wm.c      the window manager side: states, hints, messages, move/size;
#             once more under openbox (Wine differs a little) if it is installed
#   clip.c    the clipboard both ways (text, HTML, files, images, INCR,
#             MULTIPLE, SAVE_TARGETS) and OLE drops as XDND
#   share.c   ANDOC_BX=shared: several processes on one server
#   perf.c    throughput of PutImage and MIT-SHM (1280x800 frames), of RENDER
#             composites and glyphs (printed, not checked)
#
# With a host C compiler, proto.c, ext.c and render.c are also built for Linux and run against a
# second private Xvfb (B, the reference); every "REF" line (event traces,
# drawing hashes, colours) must be the same as BX's, except the scenes listed
# in KNOWN_DIFF below. render.c's scenes are compared pixel by pixel: channels
# may differ by 1 (the protocol leaves rounding open; the exceptions are in
# render.c, known[]). Without Xvfb the test is skipped (exit 0, "bx: SKIP").
#
# With PRETTYSUITE=<prettysuite checkout>, mdpretty is built both ways and its
# window under Wine+BX must be pixel-identical to the native one on Xvfb B
# (needs xdotool, xwininfo, ImageMagick import and compare). Screenshots go to
# tests/out/bx/. editpretty is driven with xdotool too: typing, then Ctrl+C
# and Ctrl+V through the clipboard bridge (checked with xclip and the saved file).
#
# Environment: ANDOC, HOSTCC (default cc), OUT_BASE (default tests/out/bx),
#   PRETTYSUITE.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
HOSTCC=${HOSTCC:-cc}
OUT=${OUT_BASE:-$ROOT/tests/out/bx}
WINE="$ROOT/tests/win/wine.sh"
SRC="$ROOT/tests/bx"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
# Known differences from the reference server (see docs/BX.md, "Gaps"):
# joins of wide dashed lines, the end pixel of some partial thin arcs.
KNOWN_DIFF=""

command -v Xvfb >/dev/null 2>&1 || { echo "bx: SKIP (no Xvfb)"; exit 0; }
[ -f "$ROOT/lib/x86_64-windows-posix/libandoc_posix.a" ] ||
  { echo "bx: lib/x86_64-windows-posix/libandoc_posix.a is missing (make rt)"; exit 1; }
mkdir -p "$OUT"

free_display() {
  n=$1
  while [ -e "/tmp/.X11-unix/X$n" ] || [ -e "/tmp/.X$n-lock" ]; do n=$((n + 1)); done
  echo "$n"
}
pids=""
start_xvfb() {
  setsid Xvfb ":$1" -screen 0 1280x1024x24 -nolisten tcp -noreset > "$OUT/xvfb$1.log" 2>&1 < /dev/null &
  pids="$pids $!"
  i=0
  while [ ! -e "/tmp/.X11-unix/X$1" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
  [ -e "/tmp/.X11-unix/X$1" ]
}
cleanup() { for p in $pids; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT INT TERM

DA=$(free_display 70)
start_xvfb "$DA" || { echo "bx: FAIL (Xvfb :$DA did not start)"; exit 1; }
DB=$(free_display $((DA + 1)))
start_xvfb "$DB" || { echo "bx: FAIL (Xvfb :$DB did not start)"; exit 1; }

fail=0
build() { # name extra-flags...
  n=$1; shift
  if ! "$ANDOC" --target=x86_64-windows-posix -O2 -o "$OUT/$n.exe" "$SRC/$n.c" "$@" > "$OUT/$n.build.log" 2>&1; then
    echo "FAIL build $n"; sed 's/^/  /' "$OUT/$n.build.log" | head -20; fail=1; return 1
  fi
}
build proto
build ext
build render
build font
build wm
build clip -lpthread
build stress -lpthread
build share
build perf
build look

# run NAME LOG TIMEOUT ARGS...: under Wine with BX; passes on exit 0 and a
# "N passed, 0 failed" summary
run() {
  n=$1 log=$2 t=$3; shift 3
  DISPLAY=:$DA timeout "$t" "$WINE" "$OUT/$n.exe" "$@" > "$log" 2>&1
  rc=$?
  sum=$(grep -E "^$n: [0-9]+ passed, [0-9]+ failed" "$log" | tail -1)
  echo "$n${*:+ $*}: ${sum#*: } (exit $rc)"
  case "$sum" in *" 0 failed") [ $rc -eq 0 ] && return 0 ;; esac
  grep -E '^(FAIL|fail)' "$log" | head -20 | sed 's/^/  /'
  fail=1
  return 1
}
[ -f "$OUT/proto.exe" ] && { run proto "$OUT/proto-l.txt" 120 l; run proto "$OUT/proto-B.txt" 120 B; }
[ -f "$OUT/ext.exe" ] && { run ext "$OUT/ext-l.txt" 120 l; run ext "$OUT/ext-B.txt" 120 B; }
[ -f "$OUT/render.exe" ] && for o in l B; do   # .img names relative: a Windows program
  (cd "$OUT" && run render "render-$o.txt" 120 $o "render-$o.img") || fail=1
done
[ -f "$OUT/font.exe" ] && { run font "$OUT/font-l.txt" 120 l; run font "$OUT/font-B.txt" 120 B; }
[ -f "$OUT/wm.exe" ] && {
  run wm "$OUT/wm-l.txt" 120 l
  if command -v openbox >/dev/null 2>&1; then
    DC=$(free_display $((DB + 1)))
    if start_xvfb "$DC"; then
      DISPLAY=:$DC setsid openbox > "$OUT/openbox.log" 2>&1 < /dev/null &
      pids="$pids $!"
      sleep 1
      saved=$DA DA=$DC
      BX_TEST_WM=1; export BX_TEST_WM
      run wm "$OUT/wm-B.txt" 120 B
      unset BX_TEST_WM
      DA=$saved
    fi
  fi
}
[ -f "$OUT/clip.exe" ] && {
  run clip "$OUT/clip-l.txt" 120 l
  run clip "$OUT/clip-B.txt" 120 B
}
[ -f "$OUT/share.exe" ] && { run share "$OUT/share.txt" 120 30; grep "^PutImage from" "$OUT/share.txt"; }
[ -f "$OUT/stress.exe" ] && run stress "$OUT/stress.txt" 300

# reference comparison: reference PROGRAM KNOWN-DIFFERENCES
reference() {
  n=$1 known=$2
  [ -f "$OUT/$n.exe" ] || return
  if ! "$HOSTCC" -O2 -o "$OUT/$n-native" "$SRC/$n.c" -lm > "$OUT/$n-native.build.log" 2>&1; then
    echo "bx: no reference comparison (host build of $n.c failed)"
    return
  fi
  for o in l B; do
    DISPLAY=:$DB timeout 120 "$OUT/$n-native" $o > "$OUT/ref-$n-$o.txt" 2>&1
    grep '^FAIL' "$OUT/ref-$n-$o.txt" | sed 's/^/  reference: /'
    grep '^REF ' "$OUT/ref-$n-$o.txt" > "$OUT/ref-$n-$o.ref"
    grep '^REF ' "$OUT/$n-$o.txt" > "$OUT/bx-$n-$o.ref"
    nref=$(wc -l < "$OUT/ref-$n-$o.ref")
    [ "$nref" -gt 0 ] || { echo "FAIL reference run ($n $o) printed no REF lines"; fail=1; continue; }
    diffs=$(diff "$OUT/ref-$n-$o.ref" "$OUT/bx-$n-$o.ref" | sed -n 's/^[<>] REF \([^ ]*\).*/\1/p' | sort -u)
    bad=""
    for d in $diffs; do
      case " $known " in *" $d "*) ;; *) bad="$bad $d" ;; esac
    done
    same=$((nref - $(echo "$diffs" | grep -c .)))
    echo "reference ($n $o): $same of $nref REF lines identical${diffs:+, differing: $(echo $diffs)}"
    [ -z "$bad" ] || { echo "FAIL reference ($n $o): unexpected differences:$bad"; fail=1; }
  done
}
if command -v "$HOSTCC" >/dev/null 2>&1; then
  reference proto "$KNOWN_DIFF"
  reference ext ""
  if "$HOSTCC" -O1 -w -o "$OUT/render-native" "$SRC/render.c" -lpthread > "$OUT/render-native.build.log" 2>&1; then
    for o in l B; do
      (cd "$OUT" && DISPLAY=:$DB timeout 120 ./render-native $o "ref-render-$o.img" | grep '^FAIL' | sed 's/^/  reference: /'
        ./render-native cmp "ref-render-$o.img" "render-$o.img" 1) || { echo "FAIL reference (render $o)"; fail=1; }
    done
    # font.c on the reference server: its own checks hold there too, and the
    # "fixed" font must have the same description
    if "$HOSTCC" -O2 -o "$OUT/font-native" "$SRC/font.c" >> "$OUT/proto-native.build.log" 2>&1; then
      DISPLAY=:$DB timeout 60 "$OUT/font-native" l > "$OUT/font-ref.txt" 2>&1
      if [ "$(grep '^REF ' "$OUT/font-ref.txt")" = "$(grep '^REF ' "$OUT/font-l.txt")" ]; then
        echo "reference font: identical"
      else
        echo "FAIL reference font: the description of \"fixed\" differs"; fail=1
      fi
    fi
  else
    echo "bx: no reference comparison (host build of render.c failed)"
  fi
fi

if [ -f "$OUT/perf.exe" ]; then
  DISPLAY=:$DA timeout 60 "$WINE" "$OUT/perf.exe" 60 2>&1 | grep '^perf' | head -1
  DISPLAY=:$DA timeout 60 "$WINE" "$OUT/perf.exe" 60 shm 2>&1 | grep '^perf' | head -1
  DISPLAY=:$DA timeout 60 "$WINE" "$OUT/perf.exe" 200 render 2>&1 | grep '^perf'
fi

# a shaped top-level and an ARGB cursor, seen by the display Wine uses
if [ -f "$OUT/look.exe" ] && command -v xdotool >/dev/null 2>&1 && command -v xwininfo >/dev/null 2>&1 &&
   "$HOSTCC" -w -o "$OUT/look-native" "$SRC/look.c" 2>/dev/null; then
  export DISPLAY=":$DA"
  timeout 30 "$WINE" "$OUT/look.exe" show 6 > "$OUT/look.txt" 2>&1 &
  lp=$! w="" i=0
  while [ -z "$w" ] && [ $i -lt 50 ]; do sleep 0.1; w=$(xdotool search --name '^bxlook$' 2>/dev/null | tail -1); i=$((i + 1)); done
  sleep 1
  look_ok=1
  xwininfo -id "$w" -shape 2>/dev/null | grep -q "shape extents: *200x150" || { echo "FAIL look: no window shape"; look_ok=0; }
  xdotool mousemove 200 175 click 1 mousemove 120 110 mousemove 121 111 sleep 0.4
  cur=$("$OUT/look-native" cursor)
  case "$cur" in "cursor hot 5,7 pixels ffff0000 8000"*) ;; *) echo "FAIL look: $cur"; look_ok=0 ;; esac
  xdotool click 1 sleep 0.3 windowfocus "$w" sleep 0.3 keydown a sleep 1 keyup a keydown shift sleep 0.1 keyup shift
  wait $lp
  keys=$(grep '^key\|^state' "$OUT/look.txt" | tr '\n' ' ')
  [ "$keys" = "key a pressed repeatedly, released once state 1 state 0 " ] || { echo "FAIL look: keys: $keys"; look_ok=0; }
  presses=$(grep '^press' "$OUT/look.txt" | tr '\n' ' ')
  [ "$presses" = "press 21 11 " ] || { echo "FAIL look: presses: $presses"; look_ok=0; }
  unset DISPLAY
  if [ $look_ok = 1 ]; then echo "look: window shape, click through its hole, ARGB cursor, detectable autorepeat, XKB state OK"; else fail=1; fi
fi

# mdpretty end to end
if [ -n "$PRETTYSUITE" ]; then
  md="$PRETTYSUITE/mdpretty"
  # what the apps share, as their build.sh names it
  ui="$PRETTYSUITE/shared/prettyui"
  UI="-I $ui/src -I $ui/third_party $ui/src/font.c $ui/src/gfx.c $ui/src/x11.c"
  for tool in xdotool xwininfo import compare; do
    command -v $tool >/dev/null 2>&1 || { echo "FAIL e2e: $tool is missing"; fail=1; }
  done
  cat > "$OUT/doc.md" <<'EOF'
# BX check

Some *emphasis*, **strong** text and `code`.

- one
- two

> a quote

    indented code
EOF
  if "$ANDOC" --target=x86_64-windows-posix -O2 -std=c11 $UI -I "$md/src" "$md"/src/*.c -o "$OUT/mdpretty.exe" -lm > "$OUT/mdpretty.build.log" 2>&1 &&
     "$HOSTCC" -O2 -std=c11 $UI -I "$md/src" "$md"/src/*.c -D_GNU_SOURCE -o "$OUT/mdpretty-native" -lm > "$OUT/mdpretty-native.build.log" 2>&1; then
    (cd "$OUT" && DISPLAY=:$DB setsid timeout 60 ./mdpretty-native doc.md > mdpretty-native.log 2>&1 < /dev/null &)
    (cd "$OUT" && DISPLAY=:$DA setsid timeout 60 "$WINE" ./mdpretty.exe doc.md > mdpretty-bx.log 2>&1 < /dev/null &)
    sleep 8
    N=$(DISPLAY=:$DB xdotool search --name mdpretty 2>/dev/null | head -1)
    geo=$(DISPLAY=:$DB xwininfo -id "$N" 2>/dev/null | awk '/Width:/{w=$2}/Height:/{h=$2}END{print w "x" h}')
    W=$(DISPLAY=:$DA xwininfo -root -tree 2>/dev/null | awk -v g=" $geo+" 'index($0, g){print $1; exit}')
    if [ -n "$N" ] && [ -n "$W" ]; then
      # the "Opened" message fades out with the clock, and its last frame stays
      # until something repaints the window: make both repaint now
      DISPLAY=:$DA xdotool windowfocus --sync "$W" key Home 2>/dev/null
      DISPLAY=:$DB xdotool windowfocus --sync "$N" key Home 2>/dev/null
      sleep 1
      DISPLAY=:$DB import -window "$N" "$OUT/mdpretty-native.png"
      DISPLAY=:$DA import -window "$W" "$OUT/mdpretty-bx.png"
      ae=$(compare -metric AE "$OUT/mdpretty-native.png" "$OUT/mdpretty-bx.png" "$OUT/mdpretty-diff.png" 2>&1)
      echo "e2e mdpretty $geo: $ae differing pixels ($OUT/mdpretty-bx.png)"
      [ "$ae" = 0 ] || fail=1
      DISPLAY=:$DA xdotool windowfocus --sync "$W" key q 2>/dev/null
      DISPLAY=:$DB xdotool windowfocus --sync "$N" key q 2>/dev/null
      sleep 3
    else
      echo "FAIL e2e: mdpretty windows not found (native '$N' $geo, BX '$W')"; fail=1
    fi
  else
    echo "FAIL e2e: mdpretty build (see $OUT/mdpretty*.build.log)"; fail=1
  fi
fi

# editpretty under Wine+BX: keyboard input (xdotool) and the clipboard bridge
# both ways (xclip on Wine's display sees the Windows clipboard)
if [ -n "$PRETTYSUITE" ] && [ -d "$PRETTYSUITE/editpretty/src" ]; then
  ep="$PRETTYSUITE/editpretty"
  if ! command -v xclip >/dev/null 2>&1; then
    echo "FAIL e2e: xclip is missing"; fail=1
  elif "$ANDOC" --target=x86_64-windows-posix -O2 -std=c11 $UI -I "$ep/src" "$ep"/src/*.c -o "$OUT/editpretty.exe" -lm > "$OUT/editpretty.build.log" 2>&1; then
    printf 'int x;\n' > "$OUT/edit.c"
    (cd "$OUT" && DISPLAY=:$DA setsid timeout 90 "$WINE" ./editpretty.exe edit.c > editpretty-bx.log 2>&1 < /dev/null &)
    sleep 8
    W=$(DISPLAY=:$DA xwininfo -root -tree 2>/dev/null | awk '/ 1180x820\+/{print $1; exit}')
    if [ -n "$W" ]; then
      DISPLAY=:$DA xdotool windowfocus --sync "$W" key ctrl+a ctrl+c
      sleep 1
      got=$(DISPLAY=:$DA timeout 5 xclip -o -selection clipboard)
      [ "$got" = "int x;" ] && echo "e2e clipboard export: ok" ||
        { echo "FAIL e2e clipboard export: got [$got]"; fail=1; }
      printf 'from xclip \303\274\342\202\254' | DISPLAY=:$DA timeout 10 xclip -i -selection clipboard -loops 2 2>/dev/null &
      xclip_pid=$!
      sleep 1
      DISPLAY=:$DA xdotool windowfocus --sync "$W" key ctrl+End type --delay 30 'typed BX'
      DISPLAY=:$DA xdotool key Return ctrl+v ctrl+s
      sleep 2
      kill $xclip_pid 2>/dev/null
      DISPLAY=:$DA import -window "$W" "$OUT/editpretty-bx.png"
      want=$(printf 'int x;\ntyped BX\nfrom xclip \303\274\342\202\254')
      if [ "$(cat "$OUT/edit.c")" = "$want" ]; then
        echo "e2e editpretty typing + clipboard import: ok ($OUT/editpretty-bx.png)"
      else
        echo "FAIL e2e editpretty: saved file is"; sed 's/^/  /' "$OUT/edit.c"; fail=1
      fi
      DISPLAY=:$DA xdotool windowfocus --sync "$W" key ctrl+q 2>/dev/null
    else
      echo "FAIL e2e: editpretty window not found"; fail=1
    fi
  else
    echo "FAIL e2e: editpretty build (see $OUT/editpretty.build.log)"; fail=1
  fi
fi

if [ $fail -eq 0 ]; then echo "bx: OK"; else echo "bx: FAIL"; exit 1; fi
