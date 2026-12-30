> **Main Engine Repository (18 C++23 Modules · 29 CLI/MCP Tools): https://github.com/reify-engine/reify**
>
> Looking for the Reify C++23 game engine, CLI, SDK, or MCP server? Star and install from **[reify-engine/reify](https://github.com/reify-engine/reify)** (`brew install reify-engine/tap/reify`).

# Reify Technical Proofs & Open-Source `/play/` Kernel

This repository holds three self-contained, single-command C++23 reproductions backing **[reify-engine.dev/proofs/](https://reify-engine.dev/proofs/)** and **[reify-engine.dev/play/](https://reify-engine.dev/play/)**.

> **Transparency note on repository revision:** An earlier version of this repository included a placeholder script comparing a `6/6` causal score against a hardcoded `1/6` RGB baseline. We removed that script completely. Every claim here is now backed by raw SHA-256 hashes, tick-by-tick trajectories, and runnable C++23 code that you can verify locally with `shasum` / `sha256sum`.

## Reproducible Proofs

| Directory | What It Proves | Real Hardware Verified | 1-Command Run |
|---|---|---|---|
| [`01-five-bugs-one-png/`](./01-five-bugs-one-png/) | Five distinct 3D visibility bugs produce **byte-for-byte identical PNGs** under standard raster inspection (`T1`) while `reify why-invisible` identifies all 5 distinct root causes (plus `T3` Vulkan multi-channel receipts) | Apple M4 Max (`Metal T1`) · NVIDIA RTX PRO 6000 (`Linux Vulkan T1 & T3`) | `cd 01-five-bugs-one-png && ./run.sh` |
| [`02-cross-isa-float-divergence/`](./02-cross-isa-float-divergence/) | A 27-line `float32` double pendulum diverges at **tick 12** (`0.2 s`) under default FMA, diverges at **tick 246** (`4.1 s`) across Apple `libm` vs `glibc 2.39` even with `-ffp-contract=off`, and stays **`0-bit` identical for 3,600 ticks** across ARM64 + Linux x86-64 (`Clang 18` & `GCC 13`) using `ae::core::det_sin` / `det_cos` — plus `ns/call` throughput and max error tables | Apple M4 Max (`ARM64`, Apple Clang) · AMD EPYC 9B45 (`Linux x86-64`, `Clang 18.1.3` + `GCC 13.3.0`, `glibc 2.39`) | `cd 02-cross-isa-float-divergence && ./run.sh` |
| [`03-play-q16-wasm-kernel/`](./03-play-q16-wasm-kernel/) | Full C++23 source code of the `149 KB` (`47 KB` gzipped) **`Q16.16` fixed-point** 4-universe physics + `48 kHz` Hertzian modal audio kernel behind [`reify-engine.dev/play/`](https://reify-engine.dev/play/), with native C++23 / WASM32 parity & `120-char` URL replay verifier (`0x706ec1091abd576b`) | Apple M4 Max (`ARM64`) · Linux `x86-64` · `WASM32` (Emscripten / Node.js / Browser) | `cd 03-play-q16-wasm-kernel && ./build.sh` |

## Important Architectural Distinction

- **`03-play-q16-wasm-kernel/` (`/play/`)** is a **standalone `Q16.16` integer fixed-point C++23 kernel** compiled to `149 KB` (`47 KB` gzipped) WebAssembly for zero-install browser play and `120-character` URL replay links. Integer arithmetic is naturally identical across CPUs and WebAssembly.
- **Reify's native C++23 engine ([`reify-engine/reify`](https://github.com/reify-engine/reify))** maintains **`IEEE-754 float` cross-ISA determinism** (`-ffp-contract=off -fno-fast-math` + `libm`-free `ae::core::det_*` math kernels), which is what **`02-cross-isa-float-divergence/`** empirically measures on real `ARM64` and `x86-64` hardware.

## Links

- **Main Engine Repository:** https://github.com/reify-engine/reify
- **Live Technical Proofs Page:** https://reify-engine.dev/proofs/
- **Live 4-Universe Browser Playground:** https://reify-engine.dev/play/
- **SUBSTRATA Selective-Link Showcase (`5` of `18` modules):** https://reify-engine.dev/#showcase
- **License:** Dual-licensed under `Apache-2.0 OR MIT` (`LICENSE-APACHE`, `LICENSE-MIT`).
