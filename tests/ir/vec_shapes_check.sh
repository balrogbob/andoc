#!/bin/sh
# Loops that must be vectorized (src/ir_vec.c): the other tests compare results
# only, so they do not see it if the vectorizer stops doing anything.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR="${ANDOC_RESOURCE_DIR:-$ROOT}"
D=$(mktemp -d)
trap 'rm -rf "${D:?}"' EXIT
cat > "$D/t.c" <<'C'
int sum(int *v, long n) { int s = 0; for (long i = 0; i < n; i++) s += v[i]; return s; }
int sum_int(int *v, int n) { int s = 0; for (int i = 0; i < n; i++) s += v[i]; return s; }
long sum_wide(int *v, unsigned long n) { long s = 0; for (unsigned long i = 0; i < n; i++) s += v[i]; return s; }
int sum_const(int *v) { int s = 0; for (int i = 0; i < 1000; i++) s += v[i]; return s; }
int sum_from_one(int *v, int n) { int s = 0; for (int i = 1; i < n; i++) s += v[i]; return s; }
int sum_le(int *v, int n) { int s = 0; for (int i = 1; i <= n; i++) s += v[i]; return s; }
void add_imm(int *v, long n) { for (long i = 0; i < n; i++) v[i] += 5; }
void add_two(double *a, double *b, long n) { for (long i = 0; i < n; i++) a[i] += b[i]; }
void scale(float *a, float k, int n) { for (int i = 0; i < n; i++) a[i] *= k; }
void fill_index(int *a, int n) { for (int i = 0; i < n; i++) a[i] = i; }
void do_while(int *a, int n) { int i = 0; do a[i] ^= 3; while (++i < n); }
C
fail=0
for t in x86_64 aarch64; do
  "$ANDOC" --target=$t-linux-gnu -O2 -fdump-ir -c "$D/t.c" -o "$D/t.o" > "$D/ir" 2>&1 || { cat "$D/ir"; exit 1; }
  for f in $(sed -n 's/^[a-z]* \([a-z_]*\)(.*/\1/p' "$D/t.c"); do
    if ! awk -v f="$f" '/^function/ { on = $2 == f } on' "$D/ir" | grep -q "vload\|vstore"; then
      echo "FAIL $t: $f is not vectorized"; fail=1
    fi
  done
done
[ $fail = 0 ] && echo "vec_shapes_check: OK"
exit $fail
