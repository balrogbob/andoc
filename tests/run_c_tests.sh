#!/usr/bin/env bash
# End-to-end test runner for the AndoC C test suite (tests/c/*.c).
#
#   tests/run_c_tests.sh [--arch x86_64|aarch64|all] [--self-check]
#                        [--cc PATH] [test-name...]
#
# For each test: compile tests/c/<t>.c with andoc (or with the host compiler
# in --self-check mode), link with the host toolchain against the helper
# objects built from common.c and abi_helper.c, run it (aarch64 under
# qemu-aarch64) and require exit status 0 and "OK" as the last output line.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
# OUT_BASE overrides the output directory (default: <repo>/tests/out).
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SRC="$ROOT/tests/c"
OUT_BASE="${OUT_BASE:-$ROOT/tests/out}"
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

arch_req=all
self_check=0
cc_override=""
names=()

usage() {
    sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch_req=${2:?--arch needs a value}; shift 2 ;;
        --arch=*) arch_req=${1#--arch=}; shift ;;
        --self-check) self_check=1; shift ;;
        --cc) cc_override=${2:?--cc needs a path}; shift 2 ;;
        --cc=*) cc_override=${1#--cc=}; shift ;;
        -h|--help) usage; exit 0 ;;
        --*) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
        *) names+=("${1%.c}"); shift ;;
    esac
done

case "$arch_req" in
    x86_64) arches=(x86_64) ;;
    aarch64) arches=(aarch64) ;;
    all) arches=(x86_64 aarch64) ;;
    *) echo "bad --arch: $arch_req" >&2; exit 2 ;;
esac

# Test list: every tests/c/*.c except the host-built support files.
if [ ${#names[@]} -eq 0 ]; then
    for f in "$SRC"/*.c; do
        b=$(basename "$f" .c)
        case "$b" in common|abi_helper) continue ;; esac
        names+=("$b")
    done
fi

host_arch=$(uname -m)

# Host compiler and linker for a target architecture.
host_cc_for() {
    if [ -n "$cc_override" ]; then echo "$cc_override"; return; fi
    case "$1" in
        x86_64) echo cc ;;
        aarch64) echo aarch64-linux-gnu-gcc ;;
    esac
}

# Command prefix used to run a binary of an architecture.
runner_for() {
    if [ "$1" = aarch64 ] && [ "$host_arch" != aarch64 ] && [ "$host_arch" != arm64 ]; then
        echo "qemu-aarch64 -L /usr/aarch64-linux-gnu"
    fi
}

total_pass=0
total_fail=0
total_skip=0
failed_list=()

run_one_arch() {
    local arch=$1
    local hostcc; hostcc=$(host_cc_for "$arch")
    local outdir="$OUT_BASE/$arch"
    local run_prefix; run_prefix=$(runner_for "$arch")
    local tgt="${arch}-linux-gnu"
    local cflags="-std=gnu11 -O0 -w"
    local mode="andoc"
    local rtlib="$ROOT/lib/$arch/libandoc_c23_gnu.a"
    [ -f "$rtlib" ] || rtlib=""
    local rt="$ROOT/lib/$arch/libandoc_rt.a"   # _BitInt code may call it
    [ -f "$rt" ] || rt=
    [ $self_check -eq 1 ] && mode="self-check"

    mkdir -p "$outdir"
    echo "== arch $arch ($mode, host compiler: $hostcc${run_prefix:+, run via qemu})"

    # Support objects are always built by the host compiler.
    if ! $hostcc $cflags -c -o "$outdir/common.o" "$SRC/common.c" \
        || ! $hostcc $cflags -c -o "$outdir/abi_helper.o" "$SRC/abi_helper.c"; then
        echo "error: cannot build support objects for $arch" >&2
        total_fail=$((total_fail + 1))
        return
    fi

    local t
    for t in "${names[@]}"; do
        local src="$SRC/$t.c"
        local obj="$outdir/$t.o"
        local exe="$outdir/$t"
        local log="$outdir/$t.log"
        local label="$arch/$t"

        if [ ! -f "$src" ]; then
            echo "FAIL $label (no such test: $src)"
            total_fail=$((total_fail + 1)); failed_list+=("$label")
            continue
        fi

        # The host's library need not have what c23_library tests.
        if [ $self_check -eq 1 ] && [ "$t" = c23_library ]; then
            echo "SKIP $label (needs andoc's library)"
            total_skip=$((total_skip + 1))
            continue
        fi

        # Tests named c23_* are C23 programs; they may need the functions of
        # andoc's runtime library that the C library lacks.
        local std="" hoststd=""
        case "$t" in c23_*) std="-std=gnu23" hoststd="-std=gnu2x" ;; esac

        rm -f "$obj" "$exe" "$log"
        local ok=1
        if [ $self_check -eq 1 ]; then
            $hostcc $cflags $hoststd -c -o "$obj" "$src" > "$log" 2>&1 || ok=0
        else
            if [ ! -x "$ANDOC" ]; then
                echo "error: andoc binary not found at $ANDOC (set ANDOC=...)" >&2
                exit 2
            fi
            "$ANDOC" --target="$tgt" $std -c -O0 -o "$obj" "$src" > "$log" 2>&1 || ok=0
        fi
        if [ $ok -eq 1 ]; then
            $hostcc -o "$exe" "$obj" "$outdir/common.o" "$outdir/abi_helper.o" \
                $rtlib $rt -lm -lpthread >> "$log" 2>&1 || ok=0
        fi
        if [ $ok -eq 1 ]; then
            local last
            # shellcheck disable=SC2086
            timeout 10 $run_prefix "$exe" > "$log.run" 2>&1
            local st=$?
            cat "$log.run" >> "$log"
            last=$(tail -n 1 "$log.run")
            if [ $st -ne 0 ]; then
                ok=0
                echo "exit status $st" >> "$log"
            elif [ "$last" != "OK" ]; then
                ok=0
                echo "missing final OK line" >> "$log"
            fi
        fi
        if [ $ok -eq 1 ]; then
            echo "PASS $label"
            total_pass=$((total_pass + 1))
        else
            echo "FAIL $label"
            head -n 20 "$log" | sed 's/^/    /'
            total_fail=$((total_fail + 1)); failed_list+=("$label")
        fi
    done
}

for a in "${arches[@]}"; do
    run_one_arch "$a"
done

echo
echo "summary: $total_pass passed, $total_fail failed, $total_skip skipped"
if [ $total_fail -ne 0 ]; then
    printf '  failed: %s\n' "${failed_list[@]}"
    exit 1
fi
exit 0
