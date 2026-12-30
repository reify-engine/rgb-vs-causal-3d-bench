# Proof 2: The Same 27-Line C++ `float32` Physics Diverges at Tick 12 (FMA) and Tick 246 (`libm`) — Zero-Bit Match Across Real `ARM64` & `x86-64`

> **Main Engine Repository:** https://github.com/reify-engine/reify

## What This Proves

In [`pendulum.cpp`](./pendulum.cpp), a 27-line fixed-step (`60 Hz`) `float32` double pendulum runs for `3,600` ticks (`60 s`) and prints the exact IEEE-754 bit patterns of both angles at every tick.

We compiled and executed the exact same source code natively on **real hardware** across two ISAs and three compilers:
- **Apple M4 Max (`ARM64`, macOS)** — Apple Clang (`Apple libm`)
- **AMD EPYC 9B45 (`x86-64`, Ubuntu 24.04)** — `Clang 18.1.3` and `GCC 13.3.0` (`glibc 2.39 libm`)

### 1. Cross-ISA & Compiler Divergence Matrix (`3,600` ticks @ `60 Hz`)

| Build A | Build B | First Bit Diff (tick) | `> 1 rad` Divergence (tick) | Max `\|Δθ₂\|` (rad) | Root Cause |
|---|---|---:|---:|---:|---|
| `ARM64` Apple Clang (`-O2` default, FMA on) | `x86-64` Clang 18 / GCC 13 (`-O2` baseline SSE2) | **12** (`0.2 s`) | **621** (`10.4 s`) | `34.31` | ARM64 emits hardware FMA by default; baseline x86-64 does not |
| `x86-64` Clang 18 (`-march=native`, FMA on) | `x86-64` Clang 18 (`-ffp-contract=off`) | **12** (`0.2 s`) | **621** (`10.4 s`) | `14.98` | Same CPU, same compiler, single flag changes FMA contraction |
| `x86-64` GCC 13 (`-std=gnu++23 -march=native`) | `x86-64` GCC 13 (`-ffp-contract=off`) | **12** (`0.2 s`) | **622** (`10.4 s`) | `9.59` | GCC `-std=gnu++23` enables `-ffp-contract=fast` vs `-std=c++23` |
| `x86-64` Clang 18 (`-march=native`, FMA on) | `x86-64` GCC 13 (`-std=gnu++23 -march=native`) | **69** (`1.15 s`) | **1,342** (`22.4 s`) | `17.29` | Clang and GCC contract different expressions into FMA |
| `ARM64` Apple Clang (`-ffp-contract=off`, Apple `libm`) | `x86-64` Clang 18 & GCC 13 (`-ffp-contract=off`, `glibc 2.39`) | **246** (`4.1 s`) | none in 3,600 ticks | `0.0017` | Apple `libm` vs `glibc 2.39` `sinf`/`cosf` differ by 1 ULP |
| `ARM64` Apple Clang (`-ffp-contract=off`, Apple `libm`) | `x86-64` Rosetta 2 (`-ffp-contract=off`, Apple `libm`) | **2,020** (`33.7 s`) | none in 3,600 ticks | — | Even same vendor's `libm` differs between `arm64` & `x86_64` |
| **`ARM64` Apple Clang (`det_*`, `-ffp-contract=off`)** | **`x86-64` Clang 18 (`det_*`, scalar & `-march=native`)** | **none** | **none** | **`0.0000`** | **0-bit identical SHA-256 `c8dd6090...a973`** |
| **`ARM64` Apple Clang (`det_*`, `-ffp-contract=off`)** | **`x86-64` GCC 13 (`det_*`, scalar & `-march=native`)** | **none** | **none** | **`0.0000`** | **0-bit identical SHA-256 `c8dd6090...a973`** |

All five `ae::core::det_sin` / `det_cos` builds across **Apple M4 Max ARM64**, **Linux x86-64 Clang 18** (scalar & AVX2), and **Linux x86-64 GCC 13** (scalar & AVX2) produced the exact same 3,600-tick output file:

```text
c8dd6090f3fbb004c19797c2107873d5affef0b441d8fae90f5e83e14390a973
```

---

### 2. `ae::core::det_sin` / `det_cos` Throughput & Accuracy (`det_math_bench.cpp`)

To answer the two questions every C++ engineer asks immediately (*"How slow is a `libm`-free `sin`/`cos`?"* and *"What is its worst-case error?"*), [`det_math_bench.cpp`](./det_math_bench.cpp) benchmarks `10,000,000` evaluations (best of 5 runs, `-O2 -ffp-contract=off -fno-fast-math`) and checks error against `std::sin((double)x)` / `std::cos((double)x)` across **all `122,228,700` `float32` bit patterns in `[2⁻¹², 2π]`**, `10M` samples in `[-1000, 1000]`, and `1M` large-angle Payne-Hanek samples in `[2²⁰, 2²⁸]`.

#### Throughput (`ns / call`, lower is better, `N = 10,000,000`)

| Function | Apple M4 Max (`ARM64`, ASIMD) | AMD EPYC 9B45 (`x86-64`, Clang 18 AVX2) | AMD EPYC 9B45 (`x86-64`, GCC 13 AVX2) |
|---|---:|---:|---:|
| `ae::core::det_sin` (scalar) | `7.07 ns` | `6.53 ns` | `7.20 ns` |
| `ae::core::det_cos` (scalar) | `6.56 ns` | `6.53 ns` | `7.21 ns` |
| `ae::core::det_sincos` (both, scalar) | `6.58 ns` | `6.90 ns` | `7.45 ns` |
| **`ae::core::det_sin_batch_simd`** (`ASIMD` / `AVX2`) | **`2.41 ns`** | **`1.55 ns`** | **`1.63 ns`** |
| **`ae::core::det_cos_batch_simd`** (`ASIMD` / `AVX2`) | **`2.37 ns`** | **`1.54 ns`** | **`1.63 ns`** |
| `std::sin(float)` (platform `libm`, scalar) | `3.69 ns` | `1.74 ns` (`glibc 2.39`) | `1.83 ns` (`glibc 2.39`) |
| `std::cos(float)` (platform `libm`, scalar) | `2.58 ns` | `1.78 ns` (`glibc 2.39`) | `1.89 ns` (`glibc 2.39`) |

*Key takeaway:* Scalar `det_sin` / `det_cos` costs `~6.5–7.2 ns/call` (`~2–3.7×` scalar `libm`), while bit-identical SIMD batches (`det_sin_batch_simd`, `det_cos_batch_simd`) run at **`1.54–1.63 ns/call` on x86-64 AVX2** and **`2.37–2.41 ns/call` on Apple M4 Max ASIMD** — **faster than scalar platform `libm`** while maintaining `0-bit` parity with scalar!

#### Accuracy vs `double`-Precision `std::sin` / `std::cos` (Identical Across All 3 Compilers & Both ISAs)

| Domain Tested | Samples | Max Absolute Error (`sin` / `cos`) | Max ULP (`\|y\| ≥ 0.5`) | Max ULP (`\|y\| ≥ 0.1`) | Raw Worst-Case ULP (near zero crossings) |
|---|---:|---:|---:|---:|---:|
| `[2⁻¹², 2π]` (exhaustive all `f32`) | `122,228,700` | `5.995e-8` / `6.019e-8` | **`1 ULP`** | **`2 ULP`** | `8,553` (`sin` near `π`) / `122,519` (`cos` near `π/2`) |
| `[-2π, 2π]` (uniform) | `10,000,000` | `6.007e-8` / `6.009e-8` | **`1 ULP`** | **`2 ULP`** | `17,106` / `1,253,842` |
| `[-1000, 1000]` (physics range) | `10,000,000` | `6.011e-8` / `6.023e-8` | **`1 ULP`** | **`2 ULP`** | `10,638` / `14,933` |
| `[2²⁰, 2²⁸]` (Payne-Hanek large angle) | `1,000,000` | `6.006e-8` / `5.986e-8` | **`1 ULP`** | **`2 ULP`** | `6,861` / `4,781` |

*Transparent numerical note:* `ae::core::det_sincos` uses a 256-entry `float32` lookup table combined via `s0 + (s0 * cm1 + c0 * sr)`. Across the entire finite domain up to `±FLT_MAX`, its **maximum absolute error is `≤ 6.03 × 10⁻⁸` (`≈ 1.01 × 2⁻²⁴`, i.e., `1 ULP` at unit scale)**. Because `s0` and `c0 * sr` cancel near roots (`sin(π)`, `cos(π/2)`), relative ULP spikes right at zero crossings where `|y| < 10⁻⁵`. For 3D physics, rotations, and kinematics, unit-scale absolute precision (`≤ 6.03e-8`) and `0-bit` cross-ISA identity are what matter — and we report both numbers transparently rather than hiding root-crossing ULP.

Full machine-readable receipts are in [`verified_results.json`](./verified_results.json).

## Reproduce in 1 Command

```sh
# Basic FMA divergence check (needs only clang++ or g++):
./run.sh

# Full cross-ISA canonical SHA-256 verification + throughput/ULP benchmark:
REIFY_SRC=/path/to/reify RUN_BENCH=1 ./run.sh
# or against an installed Reify v0.3.0 SDK:
REIFY_SDK=/path/to/reify-v0.3.0-sdk RUN_BENCH=1 ./run.sh
```

## What Is Still Unmeasured

- Windows (`MSVC` / `clang-cl`) is not included in this matrix yet (documented in [`UNMEASURED_v0.3.0.md`](https://github.com/reify-engine/reify/blob/main/docs/UNMEASURED_v0.3.0.md)).
