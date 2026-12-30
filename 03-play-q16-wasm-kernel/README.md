# Proof 3: Open-Source `/play/` `149 KB` (`47 KB` gz) `Q16.16` Fixed-Point C++23 WASM Kernel & `120-Char` URL Replay

> **Main Engine Repository (Native `IEEE-754 float` Engine · 18 C++23 Modules · 29 CLI/MCP Tools):** https://github.com/reify-engine/reify
> **Live Browser Demo:** https://reify-engine.dev/play/

---

## Important Distinction: `/play/` Q16.16 Kernel vs Reify Native Engine

**Do not conflate this standalone browser kernel with Reify's native C++23 engine modules:**

| Property | `/play/` Kernel (`03-play-q16-wasm-kernel/`) | Reify Native Engine ([`reify-engine/reify`](https://github.com/reify-engine/reify)) |
|---|---|---|
| **Numeric type** | Pure `Q16.16` (`int64_t` + `__int128`) fixed-point integers | Native **`IEEE-754 float`** (`-ffp-contract=off -fno-fast-math`) |
| **Transcendentals** | Integer Bhaskara `sin`/`cos`, integer `isqrt128` | `libm`-free `ae::core::det_sin`/`det_cos`/`det_atan2`/`det_sqrt` (scalar + ASIMD/AVX2 SIMD) |
| **Why it is deterministic** | Integer arithmetic is naturally identical across CPUs & WASM | Eliminates FMA contraction & platform `libm` drift (proven in [`02-cross-isa-float-divergence/`](../02-cross-isa-float-divergence/)) |
| **Purpose** | Zero-install `149 KB` (`47 KB` gzipped) browser demo & `120-char` URL replays | Full 3D game engine (`18` selective-link C++23 modules, `29` CLI/MCP tools, Metal/Vulkan causal inspection, Jolt physics) |

---

## What Is Open-Sourced Here

- `src/reify_multiverse.hpp` (`19.8 KB`) & `src/reify_multiverse.cpp` (`81.2 KB`) — Complete C++23 source code of the 4-universe rigid-body physics solver, 34-block fortress generator, and `48 kHz` Hertzian modal contact audio synthesizer.
- `wasm/reify_multiverse.wasm` (`152,508` bytes = `149 KB` raw, `47,814` bytes = `47 KB` gzipped, SHA-256 `82a8eb165bf9670689f4d17d3bb338b22195e0f0a7b779ee989fbe6ef9e91058`) & `wasm/reify_multiverse.js` — Exact ES6 module shipped on `https://reify-engine.dev/play/`.
- `verify_url_replay.mjs` & `src/verify_url_cli.cpp` — Replays any `120-character` `/play/` URL in **both** WebAssembly (Node.js) and native C++23 (`ARM64` / `x86-64`) and verifies the exact 64-bit state hash.
- `challenge_wasm.mjs` & `src/challenge_cli.cpp` — 16-run randomized cross-target parity test (native C++23 vs shipped WASM32).
- `nudge_all.mjs` — Perturbs each of the 9 aim parameters (`az`, `yaw`, `pitch` × 3 shots) by `±1` integer unit (`18` cases total) and verifies all `18` diverge to distinct 64-bit hashes.

### Verified Reference `120-Character` Replay URL

```text
https://reify-engine.dev/play/?challenge=1&seed=0x21f1c19d970458ca&s1=cq3t8z&s2=5hqdya4y&s3=1gnwhmqe7&h=706ec1091abd576b
```

- **Length:** `120` characters total
- **Payload:** 64-bit seed + 3 base-36 packed shots (`delta_ticks`, `azimuth`, `yaw`, `pitch`) + 64-bit expected Merkle hash
- **Simulation:** `34` blocks × `4` gravities (`1.00g` Basalt, `0.38g` Titanium, `0.17g` Obsidian glass, `2.53g` Amber crystal) stepped for **`565` ticks**
- **Verified Hash (Native C++23 ARM64 == Native C++23 x86-64 == Shipped WASM32):** **`0x706ec1091abd576b`**

---

## Reproduce in 1 Command

```sh
# Compiles native C++23 verifiers, runs native-vs-WASM 16-seed parity,
# verifies the 120-char URL replay hash (0x706ec1091abd576b) on both native & WASM,
# and runs the 18-case ±1-unit sensitivity test:
./build.sh

# Optional: rebuild WASM from source with Emscripten (em++):
BUILD_WASM=1 ./build.sh

# Verify any custom /play/ URL in Node.js:
node verify_url_replay.mjs 'https://reify-engine.dev/play/?challenge=1&seed=0x21f1c19d970458ca&s1=cq3t8z&s2=5hqdya4y&s3=1gnwhmqe7&h=706ec1091abd576b'
```

## License

Dual-licensed under `Apache-2.0 OR MIT` (see root `LICENSE-APACHE` and `LICENSE-MIT`).
