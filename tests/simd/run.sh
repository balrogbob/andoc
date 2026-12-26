#!/usr/bin/env bash
# Tests every function of the SIMD headers against gcc's.
#
#   tests/simd/run.sh [--arch x86_64|aarch64] [options]
#
# The work is done by tests/simd/<arch>.py on top of common.py; --help lists
# the options (compiler, flags, language, jobs, names of functions).
set -eu

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
arch=x86_64
args=()
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch=${2:?--arch needs a value}; shift 2 ;;
        --arch=*) arch=${1#--arch=}; shift ;;
        *) args+=("$1"); shift ;;
    esac
done
case "$arch" in
    x86_64) module=x86 ;;
    aarch64|arm64) module=arm64 ;;
    *) echo "unknown architecture: $arch" >&2; exit 2 ;;
esac
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
exec python3 -B "$ROOT/tests/simd/$module.py" ${args[@]+"${args[@]}"}
