#!/bin/bash
# Build real PyPI sdists with andoc as the C compiler (setuptools CC/LDSHARED),
# check every wheel contains compiled extensions, and run each package's own
# tests where it ships them. Host: x86_64 Linux with python3.13 + headers.
#
#   tests/pypi/run.sh [work-dir]
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
W=${1:-${TMPDIR:-/tmp}/andoc-pypi}
PY=${PY:-python3.13}
mkdir -p "$W/dl" "$W/wheels" "$W/logs"
rm -f "$W"/wheels/*.whl

[ -x "$ROOT/andoc" ] || { echo "build andoc first (make)"; exit 2; }
[ -x "$W/venv/bin/python" ] || "$PY" -m venv "$W/venv"
"$W/venv/bin/pip" -q install setuptools wheel >/dev/null 2>&1

PKGS="markupsafe==3.0.4 simplejson==4.3.0 wrapt==2.5.2 bitarray==3.13.0 multidict==7.3.0"
"$W/venv/bin/pip" -q download --no-binary :all: --no-deps -d "$W/dl" $PKGS >/dev/null 2>&1

export CC="$ROOT/andoc" LDSHARED="$ROOT/andoc -shared" CXX=/bin/false
export ANDOC_RESOURCE_DIR="$ROOT"
fail=0
for sd in "$W"/dl/*.tar.gz; do
  name=$(basename "$sd" .tar.gz)
  if "$W/venv/bin/pip" wheel --no-build-isolation --no-deps --no-binary :all: \
       -w "$W/wheels" "$sd" > "$W/logs/$name.log" 2>&1; then
    whl=$(ls "$W"/wheels/"${name%%-*}"*.whl 2>/dev/null | head -1)
    n=$(unzip -l "$whl" | grep -c '\.so$')
    if [ "$n" -gt 0 ]; then echo "PASS build $name ($n extensions)"; else echo "FAIL build $name (no extensions: C build fell back)"; fail=1; fi
  else
    echo "FAIL build $name (see $W/logs/$name.log)"; fail=1
  fi
done

"$W/venv/bin/pip" -q install --force-reinstall --no-deps "$W"/wheels/*.whl >/dev/null 2>&1
SP=$("$W/venv/bin/python" -c 'import sysconfig; print(sysconfig.get_paths()["purelib"])')
check() { if "$@" > "$W/logs/check.log" 2>&1; then echo "PASS $label"; else echo "FAIL $label"; tail -5 "$W/logs/check.log"; fail=1; fi; }
label="bitarray test suite"; check "$W/venv/bin/python" -c 'import bitarray,sys; r=bitarray.test(verbosity=0); sys.exit(not r.wasSuccessful())'
label="simplejson test suite (C speedups)"; check "$W/venv/bin/python" -c '
import sys, unittest, simplejson.encoder as e
assert e.c_make_encoder is not None
r = unittest.TextTestRunner(verbosity=0).run(unittest.defaultTestLoader.discover("'"$SP"'/simplejson/tests", top_level_dir="'"$SP"'"))
sys.exit(not r.wasSuccessful())'
label="markupsafe speedups"; check "$W/venv/bin/python" -c '
import markupsafe, markupsafe._speedups
assert str(markupsafe.escape("<a&\"b>")) == "&lt;a&amp;&#34;b&gt;"'
label="wrapt C wrappers"; check "$W/venv/bin/python" -c '
import wrapt, wrapt._wrappers
@wrapt.decorator
def dbl(w, i, a, k): return 2 * w(*a, **k)
@dbl
def f(x): return x + 1
assert f(20) == 42'
label="multidict C extension"; check "$W/venv/bin/python" -c '
import multidict, multidict._multidict
d = multidict.MultiDict([("a", 1), ("b", 2), ("a", 3)])
assert d.getall("a") == [1, 3] and len(d) == 3'
exit $fail
