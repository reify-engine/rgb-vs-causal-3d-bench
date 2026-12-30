# `rgb-vs-causal-3d-bench` — Why 3D PNG Screenshots Lie to Coding Agents

> [!IMPORTANT]
> **★ Star the Main Engine Repository: [`https://github.com/reify-engine/reify`](https://github.com/reify-engine/reify)** · **[▶ Play Live 149 KB (47 KB gzipped) C++23 WASM Challenge (0 install)](https://reify-engine.dev/play/)** · **[Built with Reify: SUBSTRATA](https://reify-engine.dev/#showcase)**
>
> **Reproduce locally in 60 seconds · 0 external assets · 0 API keys · Dual-licensed [`Apache-2.0`](LICENSE-APACHE) OR [`MIT`](LICENSE-MIT)**

---

## The Problem

When you ask a coding agent (**Claude Code**, **Codex**, **Cursor**, **Antigravity**) to debug a 3D game using only rendered RGB PNG screenshots, **four completely different root causes produce the exact same pixels (`0` visible pixels of the target object)**:

1. The entity is **100% depth-occluded** behind another mesh (`entity:42` behind pillar `entity:99`).
2. The entity drifted **outside the camera frustum** (`entity:43` at `x = +18 m`).
3. The entity spawned **behind the camera** (`entity:44` at `z = +12 m`, behind eye `z = +7.2 m`).
4. A **mm-vs-m scale typo** (`0.0005 m`) shrank the entity below 1 pixel (`entity:46`).

And a fifth case — **same-material camouflage overlap** (`entity:45` flush against matte concrete wall `entity:88`) — defeats RGB color-thresholding heuristics while remaining trivial for a 32-bit GPU `ObjectID` buffer.

---

## Measured Results (`Reify v0.3.0`, Apple M4 Max Metal GPU, `640x360`, 0 External Assets)

Verified end-to-end with `run_benchmark.sh` (`build_ms: 593 ms`, `0-bit` replay hash `393ea41d16f9874d48bc787cea1987735189829d57e1b1d67cd9c515573bd777`, `gpu_pixels_observed: true`, `nan_inf_count: 0`):

| Entity | Benchmark Case | RGB-Only Root Cause | Reify Causal Stage / Reason | Visible Px | GPU Probe | Exact Causal Proof |
|---:|---|:---:|---|---:|:---:|---|
| `entity:42` | `CASE_1_OCCLUDED` | **AMBIGUOUS** | `STAGE_B_OCCLUSION` / `OCCLUDED_BY_DEPTH` | `0` | `True` | `2,350` solo px occluded `100%` by **`entity:99`** |
| `entity:43` | `CASE_2_OFF_FRUSTUM` | **AMBIGUOUS** | `STAGE_A_FRUSTUM` / `OUTSIDE_FRUSTUM` | `0` | `True` | `in_frustum: false`, `world_pos_m: [18.0, 1.2, 0.0]` |
| `entity:44` | `CASE_3_BEHIND_CAMERA` | **AMBIGUOUS** | `STAGE_A_FRUSTUM` / `OUTSIDE_FRUSTUM` | `0` | `True` | `in_frustum: false`, `world_pos_m: [0.0, 1.2, 12.0]` behind `cam_pos_m.z = 7.2` |
| `entity:45` | `CASE_4_CAMOUFLAGE` | **AMBIGUOUS** | `VISIBLE` / `VISIBLE` | **`3,818`** | `True` | Clean 32-bit `ObjectID` bbox `[102, 134, 67, 60]` despite identical PBR material to `entity:88` |
| `entity:46` | `CASE_5_SUBPIXEL_SCALE` | **AMBIGUOUS** | `STAGE_B_RASTER` / `SUBPIXEL_OR_CULLED` | `0` | `True` | `axis_scales: [0.0005, 0.0005, 0.0005]`, `det_3x3: 0.000000` |
| `entity:47` | `CASE_6_VISIBLE_CONTROL` | PASS | `VISIBLE` / `VISIBLE` | **`6,384`** | `True` | Clean control bbox `[479, 150, 96, 70]` (0 false positives) |

**Structural Observability Score:**
- **Single-View RGB Structural Observability Baseline:** **`1 / 6`** (`16.7%`)
- **Reify v0.3.0 Structured Causal Probes (`ObjectID` + Depth/Occlusion + `why-invisible`):** **`6 / 6`** (`100.0%`)

> [!NOTE]
> **Methodology Clarification:** The `1 / 6` RGB column reflects the **deterministic structural observability baseline** defined in [`evaluate_rgb_vs_causal.py`](evaluate_rgb_vs_causal.py) — capturing single-view RGB pixel ambiguity (four distinct failure modes collapse to `0` visible target pixels, and one shares an identical PBR material with its backdrop) rather than running a vision-language model over PNG pixels. Contrast this with Reify's structured multi-channel causal probes (6-channel G-buffer/ID/depth/occlusion/audio causal probes on Linux Vulkan and 4-channel `rgba8`/`depth`/`object_id`/`shadow_mask` + `why-invisible` probes on macOS Metal), which expose the missing root-cause channels directly from the renderer.

### Sample Raw Output (`reify why-invisible --target entity:42`)

```json
{
  "schema": "reify.why_missing/1",
  "stage": "STAGE_B_OCCLUSION",
  "reason": "OCCLUDED_BY_DEPTH",
  "visible": false,
  "visible_pixels": 0,
  "summary": "Target rasterized 2350 solo pixel(s) on Metal and was depth-occluded by foreground entity 99.",
  "occluders": [
    { "occluder_entity_id": 99, "occluded_frags": 2350, "share": 1.0 }
  ]
}
```

---

## Reproduce on Your Machine in 60 Seconds (`macOS Apple Silicon` or `Linux x86_64`)

```sh
# 1. Install Reify v0.3.0 CLI + relocatable C++23 SDK
brew install reify-engine/tap/reify
# (or: curl -fsSL https://reify-engine.dev/install.sh | sh)

# 2. Run the full 6-case benchmark (compile + 0-bit replay + native GPU inspect + 6 causal probes)
./run_benchmark.sh
```

Want to inspect the rendered scene visually or feed it to your own coding agent?
- Point any agent to `src/bench_scene_v3.cpp` + `scene_manifest.json` and ask it to fix all 5 defects using **only `inspect_rgb.png`** vs. **`reify why-invisible`**, then compare iteration count and token burn.

---

## Built on Reify v0.3.0 (`Apache-2.0 OR MIT`)

If you want deterministic C++23 3D simulation, frozen `208-byte` C ABI (`0x2aef63a7477ad85e`), `18` selective-link CMake modules, `29` CLI & MCP tools, and native Metal / Vulkan 1.4 causal debugging for your coding agents:

- **★ Star the Main Engine Repository:** [`https://github.com/reify-engine/reify`](https://github.com/reify-engine/reify)
- **▶ Live 149 KB (47 KB gzipped) C++23 WASM Playground (0 install):** [`https://reify-engine.dev/play/`](https://reify-engine.dev/play/)
- **Built with Reify (`SUBSTRATA` Showcase):** [`https://reify-engine.dev/#showcase`](https://reify-engine.dev/#showcase) — selectively links 5 Reify SDK `v0.3.0` modules (`core`, `session`, `audio`, `audio_device`, `platform`) for deterministic `.aei3` replay and `ae::audio`, paired with `SUBSTRATA`'s own custom Apple Metal hardware path tracer.
- **1-Click GitHub Codespaces 3D Starter:** [`https://github.com/reify-engine/reify-starter-3d`](https://github.com/reify-engine/reify-starter-3d)
- **GitHub Action & OCI Container (`ghcr.io/reify-engine/reify-sdk:0.3.0`):** [`https://github.com/reify-engine/setup-reify`](https://github.com/reify-engine/setup-reify)
- **Agent Skill Pack & 29-Tool MCP Adapter:** [`https://github.com/reify-engine/reify-agent-skill`](https://github.com/reify-engine/reify-agent-skill)
- **Agent Reference (`llms.txt`):** [`https://reify-engine.dev/llms.txt`](https://reify-engine.dev/llms.txt)
