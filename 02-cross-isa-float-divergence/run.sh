#!/usr/bin/env bash
# Runs the 27-line C++23 double pendulum across FMA / libm / ae::core::det_* configurations.
# Works on macOS (Apple Silicon) or Linux (x86_64 Clang 18 / GCC 13).
# Pass REIFY_SRC=/path/to/reify (clone of https://github.com/reify-engine/reify) OR REIFY_SDK=/path/to/reify-sdk
# to include the ae::core::det_sin/det_cos builds and throughput/ULP benchmark.
set -euo pipefail
cd "$(dirname "$0")"

CXX="${CXX:-clang++}"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT

echo "Host: $(uname -s) $(uname -m) | Compiler: $("$CXX" --version | head -n 1)"

"$CXX" -std=c++23 -O2 -ffp-contract=on  -DDET=0 pendulum.cpp -o "$W/libm_fma_on"
"$CXX" -std=c++23 -O2 -ffp-contract=off -DDET=0 pendulum.cpp -o "$W/libm_fma_off"
if [ "$(uname -m)" = "x86_64" ]; then
  "$CXX" -std=c++23 -O2 -march=native -ffp-contract=on -DDET=0 pendulum.cpp -o "$W/libm_native_fma_on"
fi

for f in "$W"/libm_*; do
  "$f" 3600 > "$f.txt"
done

DET_BUILT=0
if [ -n "${REIFY_SRC:-}" ]; then
  M="$REIFY_SRC/engine/modules/core"
  "$CXX" -std=c++23 -O2 -ffp-contract=off -fno-fast-math -DDET=1 -I"$M/include" pendulum.cpp "$M/src/core/det_math.cpp" -o "$W/det_off"
  "$W/det_off" 3600 > "$W/det_off.txt"
  "$CXX" -std=c++23 -O2 -ffp-contract=off -fno-fast-math -I"$M/include" det_math_bench.cpp "$M/src/core/det_math.cpp" -o "$W/det_math_bench"
  DET_BUILT=1
elif [ -n "${REIFY_SDK:-}" ]; then
  "$CXX" -std=c++23 -O2 -ffp-contract=off -fno-fast-math -DDET=1 -I"$REIFY_SDK/include" pendulum.cpp "$REIFY_SDK/lib/libae_core.a" -o "$W/det_off"
  "$W/det_off" 3600 > "$W/det_off.txt"
  "$CXX" -std=c++23 -O2 -ffp-contract=off -fno-fast-math -I"$REIFY_SDK/include" det_math_bench.cpp "$REIFY_SDK/lib/libae_core.a" -o "$W/det_math_bench"
  DET_BUILT=1
fi

python3 - "$W" "$DET_BUILT" <<'PY'
import glob, hashlib, os, sys
w, det_built = sys.argv[1], int(sys.argv[2])
CANONICAL_DET_SHA256 = "c8dd6090f3fbb004c19797c2107873d5affef0b441d8fae90f5e83e14390a973"

files = sorted(glob.glob(f"{w}/*.txt"))
data = {os.path.basename(f)[:-4]: [l.split() for l in open(f)] for f in files}
print("\n=== Trajectory SHA-256 (3,600 ticks @ 60 Hz) ===")
for f in files:
    name = os.path.basename(f)[:-4]
    h = hashlib.sha256(open(f, "rb").read()).hexdigest()
    tag = "  <-- MATCHES CANONICAL ARM64/x86-64/Clang/GCC HASH" if h == CANONICAL_DET_SHA256 else ""
    print(f"  {name:22s} {h}{tag}")

def cmp(a, b):
    if a not in data or b not in data: return
    x, y = data[a], data[b]
    first = next((i + 1 for i in range(len(x)) if x[i][1:3] != y[i][1:3]), None)
    rad = next((i + 1 for i in range(len(x)) if abs(float(x[i][3]) - float(y[i][3])) > 1.0), None)
    print(f"  {a} vs {b}: first differing tick = {first}, >1 rad apart = {rad}")

print("\n=== Local Comparisons ===")
cmp("libm_fma_on", "libm_fma_off")
cmp("libm_native_fma_on", "libm_fma_off")
if det_built:
    h_det = hashlib.sha256(open(f"{w}/det_off.txt", "rb").read()).hexdigest()
    assert h_det == CANONICAL_DET_SHA256, f"Expected {CANONICAL_DET_SHA256}, got {h_det}"
    print("PASS: det_off matches canonical cross-ISA SHA-256 across 3,600 ticks.")
PY

if [ "$DET_BUILT" -eq 1 ] && [ "${RUN_BENCH:-0}" = "1" ]; then
  echo ""
  echo "=== ae::core::det_sin / det_cos Benchmark & Accuracy ==="
  "$W/det_math_bench"
fi
