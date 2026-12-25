#!/bin/bash
# Build real C++ packages of PyPI with andoc++, run their own test suites, and
# load extensions of andoc++ and g++ into one process. Host: x86_64 Linux with
# python3.13 + headers; readelf and g++ are used where they are there.
#
#   tests/pypi/cxx.sh [work-dir]
#
# OPT (default "-O2") is added to the flags of every compilation.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
W=${1:-${TMPDIR:-/tmp}/andoc-pypi-cxx}
PY=${PY:-python3.13}
OPT=${OPT:--O2}
PKGS="kiwisolver==1.5.1 ujson==6.1.0 datrie==0.8.3 murmurhash==1.0.16 cymem==2.0.16 preshed==3.0.16
  python-rapidjson==1.26 greenlet==3.5.6"
# The metadata of preshed takes cymem and murmurhash; ours replace these.
TOOLS="cymem==2.0.16 murmurhash==1.0.16 setuptools wheel setuptools_scm cppy==1.3.1 cython==3.3.2 pytest hypothesis pytz psutil objgraph pybind11==3.1.0"

[ -x "$ROOT/andoc" ] && [ -f "$ROOT/lib/x86_64/libandocxx.a" ] || { echo "build andoc first (make && make rt)"; exit 2; }
mkdir -p "$W/dl" "$W/src" "$W/logs" "$W/bin" "$W/two"
W=$(cd "$W" && pwd)
[ -x "$W/venv/bin/python" ] || "$PY" -m venv "$W/venv"
PIP="$W/venv/bin/pip --disable-pip-version-check"
$PIP -q install $TOOLS > "$W/logs/tools.log" 2>&1 || { tail -5 "$W/logs/tools.log"; exit 2; }
$PIP -q download --no-binary :all: --no-build-isolation --no-deps -d "$W/dl" $PKGS > "$W/logs/download.log" 2>&1 ||
  { tail -5 "$W/logs/download.log"; exit 2; }

export ANDOC_RESOURCE_DIR="$ROOT"
for n in cc c++; do
  personality=$([ $n = cc ] && echo andoc || echo andoc++)
  ln -sf "$ROOT/andoc" "$W/bin/$personality"
  printf '#!/bin/sh\nexec "%s" "$@" %s\n' "$W/bin/$personality" "$OPT" > "$W/bin/$n"
  chmod +x "$W/bin/$n"
done
export CC="$W/bin/cc" CXX="$W/bin/c++" LDSHARED="$W/bin/cc -shared" LDCXXSHARED="$W/bin/c++ -shared"
PYTHON="$W/venv/bin/python"

fail=0
check() {   # check LABEL COMMAND...
  label=$1
  shift
  if "$@" > "$W/logs/check.log" 2>&1; then
    echo "PASS $label"
  else
    echo "FAIL $label"
    tail -${LINES_SHOWN:-15} "$W/logs/check.log"
    fail=1
  fi
}

# Nothing of a C++ library is needed or exported by the shared object $1.
clean() {
  if readelf -d "$1" | grep NEEDED | grep -E 'stdc|libc\+\+|gcc_s'; then return 1; fi
  ! readelf -W --dyn-syms "$1" | awk '$7 != "UND" && NF >= 8 { print $8 }' |
    grep -E '^(_ZNK?S[a-z]|_ZN?K?St|__cxa|__gxx|_Unwind|_Zn|_Zd)'
}

for sd in "$W"/dl/*.tar.gz; do
  name=$(basename "$sd" .tar.gz)
  dir=$W/src/$name
  if [ ! -d "$dir" ]; then
    mkdir -p "$dir" && tar -xzf "$sd" -C "$dir" --strip-components=1
  fi
  start=$(date +%s)
  if $PIP install -v --force-reinstall --no-cache-dir --no-build-isolation --no-deps "$dir" > "$W/logs/$name.log" 2>&1; then
    echo "PASS build $name ($(($(date +%s) - start)) s)"
  else
    echo "FAIL build $name (see $W/logs/$name.log)"
    grep -m5 'error' "$W/logs/$name.log"
    fail=1
  fi
done
SP=$("$PYTHON" -c 'import sysconfig; print(sysconfig.get_paths()["platlib"])')
if command -v readelf > /dev/null; then
  for so in $(find "$SP" -name '*.so' \( -path '*kiwi*' -o -name 'ujson*' -o -name 'datrie*' -o -path '*preshed*' \
                -o -name 'rapidjson*' -o -path '*greenlet*' \)); do
    check "symbols of $(basename "$so" | sed 's/\..*//')" clean "$so"
  done
fi

# Each package's tests, where the installed package is what is imported.
suite() {   # suite PACKAGE TESTS [pytest arguments]
  pkg=$1
  tests=$2
  shift 2
  case $tests in
  /* | "$pkg") ;;
  *) tests=$(echo "$W"/src/$pkg-*/$tests) ;;
  esac
  cd "$W/two" || exit 2
  check "$pkg: its own tests" "$PYTHON" -m pytest -q -p no:cacheprovider "$@" "$tests"
}
suite kiwisolver py/tests
suite ujson tests
suite datrie tests
suite murmurhash "$SP/murmurhash/tests"
suite cymem "$SP/cymem/tests"
suite preshed "$SP/preshed/tests"
suite python_rapidjson tests -k 'not circular'      # recurses to the limit of the stack
suite greenlet greenlet --pyargs -k 'not leak'

# Extensions of andoc++, at two levels, and of g++ in one process.
cd "$W/two" || exit 2
inc="-std=c++17 -shared -fPIC -fvisibility=hidden $("$PYTHON" -m pybind11 --includes)"
ext=$ROOT/tests/pypi/cxx/ext.cpp
check "pybind11 module, -O0" "$W/bin/andoc++" -O0 $inc -DNAME=ours0 "$ext" -o ours0.so
check "pybind11 module, -O2" "$W/bin/andoc++" -O2 $inc -DNAME=ours2 "$ext" -o ours2.so
drive=$ROOT/tests/pypi/cxx/drive.py
export PYTHONPATH=$W/two
check "one module" "$PYTHON" "$drive" ours0
check "two modules" "$PYTHON" "$drive" ours2 ours0
if command -v readelf > /dev/null; then check "symbols of ours2" clean ours2.so; fi
if command -v g++ > /dev/null; then
  check "g++'s module" g++ -w -O1 $inc -DNAME=theirs "$ext" -o theirs.so
  check "ours before g++'s" "$PYTHON" "$drive" ours2 theirs
  check "g++'s before ours" "$PYTHON" "$drive" theirs ours0 ours2
fi
exit $fail
