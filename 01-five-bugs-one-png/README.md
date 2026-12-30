# Proof 1: Five Different 3D Bugs, One Byte-Identical PNG

> **Main Engine Repository:** https://github.com/reify-engine/reify

![Five distinct 3D visibility bugs produce one byte-identical PNG while reify why-invisible identifies all 5 root causes](./five_bugs_one_png_2400x1350.png)

## What This Proves

When a 3D mesh disappears from a rendered frame, a static screenshot contains zero information about *why* it vanished.

In `src/bench_scene_v3.cpp`, the same 1280×720 camera renders six deterministic seeds (`entity:42` is the target crimson cube):

| Seed | Injected Defect | `Apple M4 Max` (`Metal T1`) PNG SHA-256 | `NVIDIA RTX PRO 6000` (`Linux Vulkan T1`) PNG SHA-256 | `reify why-invisible --target entity:42` |
|---:|---|---|---|---|
| `1` | Behind occluder pillar (`z = -1.4 m`) | `def2a312...d9e9` | `8c259e17...f97b` | `OCCLUDED_BY_DEPTH` (`T1` Metal) / `DEPTH_OCCLUDED` (`T1`/`T3` Vulkan) · occluder `entity:99` |
| `2` | Outside frustum right (`x = 18.0 m`) | `def2a312...d9e9` | `8c259e17...f97b` | `OUTSIDE_FRUSTUM` / `OUT_OF_FRUSTUM` (`x = 18.0 m`) |
| `3` | Behind camera (`z = 12.0 m`, camera at `7.2 m`) | `def2a312...d9e9` | `8c259e17...f97b` | `OUTSIDE_FRUSTUM` / `OUT_OF_FRUSTUM` (`z = 12.0 m`) |
| `4` | Millimeter-as-meter scale (`0.0005×`) | `def2a312...d9e9` | `8c259e17...f97b` | `SUBPIXEL_OR_CULLED` / `DEGENERATE_OR_SUBPIXEL` |
| `6` | Never submitted to draw table | `def2a312...d9e9` | `8c259e17...f97b` | `NOT_SUBMITTED` |
| `5` | **Control:** visible in center | `94a95097...e0fc` | `da54bc70...bc1f` | `VISIBLE` (`62,460` visible pixels) |

All five defective builds produce **byte-for-byte identical PNGs** on **both** Apple Silicon Metal (`T1`) and Linux NVIDIA Vulkan (`T1`):
- Apple M4 Max Metal (`T1`, `inspect_rgb.png`): `def2a312603c455608f5af60a393b03421e824a6736f4a9eb776ba3ddeffd9e9` (5 of 5 identical)
- NVIDIA RTX PRO 6000 Linux Vulkan (`T1`, `ch0_rgb.png`): `8c259e17728e76740d106776961f33ee08a4634e45e2f0c2ec6b1f39a6f1f97b` (5 of 5 identical)

### Note on Linux Vulkan `T3` (Hardware Ray-Traced Multi-Channel Tier)

We also ran `--tier T3` on `NVIDIA RTX PRO 6000 Blackwell` (driver `595.112.07`):
- `ch1_depth.png`, `ch4_shadow.png`, and `ch3_object_draw_id.png` are **5 of 5 byte-identical** across all five defects (`depth=f56d401ca240...`, `shadow=2c3d4f999837...`, `packed_id=623aae43acf4...`).
- On `ch0_rgb.png`, seeds `4` and `6` are byte-identical (`bac32030...ee54`), while seeds `1`, `2`, and `3` show tiny `±1..5/255` luminance deltas from `T3` indirect/RT lighting bounce off the non-culled 1 m cube (`max_channel_delta = 5` for occluded, `1` for off-screen right, `2` for behind camera; versus `max_channel_delta = 115` and `429,435` changed pixels for the visible control).
- `reify why-invisible --tier T3` identifies all 6 exact pipeline stages and root causes (`DEPTH_OCCLUDED`, `OUT_OF_FRUSTUM`, `OUT_OF_FRUSTUM`, `DEGENERATE_OR_SUBPIXEL`, `VISIBLE` `62,470` px, `NOT_SUBMITTED`).

Full SHA-256 receipts are archived in [`verified_receipts.json`](./verified_receipts.json).

## Reproduce in 1 Command

```sh
# Install Reify v0.3.0 (macOS Apple Silicon or Linux x86_64):
# brew install reify-engine/tap/reify
# or: curl -fsSL https://reify-engine.dev/install.sh | sh

./run.sh            # Default T1 raster proof (macOS Metal or Linux Vulkan)
TIER=T3 ./run.sh    # Optional Linux Vulkan T3 6-channel proof
```

## Scope & Honest Limitations

- `reify why-invisible` works only on games compiled against Reify's ABI (`reify-engine/reify`), not on Unity, Unreal, or three.js scenes.
- This proof establishes that a static screenshot is information-theoretically blind to these 5 failure classes. Measuring end-to-end coding agent fix rate and token cost when agents also have source code and camera control requires a separate multi-model benchmark (not claimed here).
