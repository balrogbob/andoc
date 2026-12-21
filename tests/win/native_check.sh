#!/bin/sh
# Builds the C runtime test programs (tests/win/crt) entirely with andoc for
# x86_64-windows, at -O0 and -O2, runs them and compares their output with the
# .expected files, and tests/win/unwind/walk.c (stack walks with
# RtlVirtualUnwind/RtlCaptureStackBackTrace through the unwind tables andoc
# emits, and msvcrt's _setjmp(buf, frame)/longjmp, which unwinds through
# them). On Windows the programs run directly; elsewhere under Wine
# (tests/win/wine.sh). Prints "native_check: OK" on success.
#
# Environment: ANDOC (default <repo>/andoc), RUN (command prefix to run an
# .exe; default: none on Windows, tests/win/wine.sh elsewhere).
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
andoc=${ANDOC:-$root/andoc}
out="$root/tests/out/win/native"
mkdir -p "$out"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*|Windows_NT) run=${RUN-} ;;
  *) run=${RUN-sh $here/wine.sh} ;;
esac
fail=0
for opt in -O0 -O2; do
  for t in t_stdio t_libc t_tls; do
    exe="$out/$t$opt.exe"
    if ! "$andoc" --target=x86_64-windows $opt "$here/crt/$t.c" "$here/crt/ctors.c" \
          -o "$exe" 2>"$out/$t$opt.build"; then
      echo "native_check: $t $opt: build failed"; cat "$out/$t$opt.build"; fail=1; continue
    fi
    ANDOC_CRT_TEST=yes $run "$exe" "first arg" second >"$out/$t$opt.out" 2>"$out/$t$opt.err"
    status=$?
    tr -d '\r' <"$out/$t$opt.out" >"$out/$t$opt.txt"
    if [ $status -ne 0 ]; then
      echo "native_check: $t $opt: exit status $status; output:"; cat "$out/$t$opt.txt"
      echo "--- stderr:"; cat "$out/$t$opt.err"
      if [ -z "$run" ] && command -v powershell.exe >/dev/null 2>&1; then
        # The shell truncates the status to 8 bits; show the full NTSTATUS.
        w=$(cygpath -w "$exe" 2>/dev/null || echo "$exe")
        powershell.exe -NoProfile -Command "\$p = Start-Process -FilePath '$w' -ArgumentList 'x' -Wait -PassThru -NoNewWindow -RedirectStandardOutput NUL; 'full exit code: 0x{0:X8}' -f \$p.ExitCode"
      fi
      fail=1
    elif [ "$(tr -d '\r' <"$here/crt/$t.expected")" != "$(cat "$out/$t$opt.txt")" ]; then
      # (plain comparison: Windows runners have no diff)
      echo "native_check: $t $opt: output differs; expected:"
      tr -d '\r' <"$here/crt/$t.expected"; echo "--- got:"; cat "$out/$t$opt.txt"; fail=1
    else
      echo "native_check: $t $opt ok"
    fi
  done
done
for opt in -O0 -O2; do
  exe="$out/walk$opt.exe"
  if ! "$andoc" --target=x86_64-windows $opt "$here/unwind/walk.c" -o "$exe" 2>"$out/walk$opt.build"; then
    echo "native_check: walk $opt: build failed"; cat "$out/walk$opt.build"; fail=1; continue
  fi
  $run "$exe" >"$out/walk$opt.out" 2>&1
  status=$?
  if [ $status -ne 0 ] || [ "$(tr -d '\r' <"$out/walk$opt.out" | tail -1)" != "walk: OK" ]; then
    echo "native_check: walk $opt: exit status $status; output:"; tr -d '\r' <"$out/walk$opt.out"
    fail=1
  else
    echo "native_check: walk $opt ok"
  fi
done
[ $fail -eq 0 ] && echo "native_check: OK"
exit $fail
