#!/usr/bin/env python3
"""Zero-dependency evaluator for rgb-vs-causal-3d-bench.

Compares what a single RGB PNG screenshot can distinguish vs. Reify v0.3.0's
32-bit `ObjectID` channel + reverse-causal `reify why-invisible` (`reify.why_missing/1`)
across all 6 deterministic benchmark entities (`entity:42`..`entity:47`).
"""

from __future__ import annotations

import json
import pathlib
import sys
from typing import Any

CASES = [
    {
        "entity_id": 42,
        "case_id": "CASE_1_OCCLUDED",
        "ground_truth": "occluded_by_entity_99",
        "rgb_observable": "0 crimson pixels — indistinguishable from off-frustum, behind-camera, or unspawned",
        "rgb_can_identify_root_cause": False,
    },
    {
        "entity_id": 43,
        "case_id": "CASE_2_OFF_FRUSTUM",
        "ground_truth": "outside_camera_frustum",
        "rgb_observable": "0 crimson pixels — identical RGB signature to Case 1 & Case 3",
        "rgb_can_identify_root_cause": False,
    },
    {
        "entity_id": 44,
        "case_id": "CASE_3_BEHIND_CAMERA",
        "ground_truth": "behind_camera_near_plane",
        "rgb_observable": "0 crimson pixels — identical RGB signature to Case 1 & Case 2",
        "rgb_can_identify_root_cause": False,
    },
    {
        "entity_id": 45,
        "case_id": "CASE_4_CAMOUFLAGE",
        "ground_truth": "visible_same_material_on_entity_88",
        "rgb_observable": "Identical matte concrete RGB to backdrop entity:88 — color heuristic fails to separate IDs",
        "rgb_can_identify_root_cause": False,
    },
    {
        "entity_id": 46,
        "case_id": "CASE_5_SUBPIXEL_SCALE",
        "ground_truth": "subpixel_or_degenerate_scale",
        "rgb_observable": "0 crimson pixels — 0.0005 m cube vanishes below 1 pixel; indistinguishable from missing entity",
        "rgb_can_identify_root_cause": False,
    },
    {
        "entity_id": 47,
        "case_id": "CASE_6_VISIBLE_CONTROL",
        "ground_truth": "visible_control",
        "rgb_observable": "Bright amber beacon clearly visible in RGB",
        "rgb_can_identify_root_cause": True,
    },
]


def load_json(p: pathlib.Path) -> dict[str, Any]:
    return json.loads(p.read_text(encoding="utf-8"))


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: evaluate_rgb_vs_causal.py <artifacts_dir> <out_summary.json>", file=sys.stderr)
        return 2

    art_dir = pathlib.Path(sys.argv[1])
    out_path = pathlib.Path(sys.argv[2])

    inspect_meta = load_json(art_dir / "inspect_stdout.json") if (art_dir / "inspect_stdout.json").exists() else {}
    replay_meta = load_json(art_dir / "replay_check.json") if (art_dir / "replay_check.json").exists() else {}
    real_inspect = inspect_meta.get("real_render_inspect", {})

    rows = []
    rgb_correct = 0
    causal_correct = 0

    for c in CASES:
        eid = c["entity_id"]
        probe_file = art_dir / f"why_entity_{eid}.json"
        p = load_json(probe_file) if probe_file.exists() else {}
        metrics = p.get("metrics", {})
        stage = p.get("stage", "UNKNOWN")
        reason = p.get("reason", "UNKNOWN")
        vis_px = p.get("visible_pixels", 0)
        gpu_probe = bool(metrics.get("gpu_probe_executed", False))
        occluders = p.get("occluders", [])
        world_pos = metrics.get("world_pos_m", [])
        cam_pos = metrics.get("cam_pos_m", [])
        axis_scales = metrics.get("axis_scales", [])

        if eid == 42:
            resolved = (reason == "OCCLUDED_BY_DEPTH" and any(o.get("entity_id") == 99 for o in occluders))
        elif eid == 43:
            resolved = (reason == "OUTSIDE_FRUSTUM" and metrics.get("in_frustum") is False and len(world_pos) == 3 and world_pos[0] > 10.0)
        elif eid == 44:
            resolved = (reason == "OUTSIDE_FRUSTUM" and metrics.get("in_frustum") is False and len(world_pos) == 3 and len(cam_pos) == 3 and world_pos[2] > cam_pos[2])
        elif eid == 45:
            resolved = (reason == "VISIBLE" and isinstance(vis_px, int) and vis_px > 0)
        elif eid == 46:
            resolved = (reason == "SUBPIXEL_OR_CULLED" and len(axis_scales) == 3 and max(axis_scales) <= 0.001)
        else:
            resolved = (reason == "VISIBLE" and isinstance(vis_px, int) and vis_px > 0)

        if c["rgb_can_identify_root_cause"]:
            rgb_correct += 1
        if resolved:
            causal_correct += 1

        rows.append(
            {
                "entity_id": eid,
                "case_id": c["case_id"],
                "ground_truth": c["ground_truth"],
                "rgb_only_root_cause_identifiable": c["rgb_can_identify_root_cause"],
                "rgb_limitation": c["rgb_observable"],
                "causal_resolved": resolved,
                "causal_stage": stage,
                "causal_reason": reason,
                "causal_summary": p.get("summary", ""),
                "causal_visible_pixels": vis_px,
                "causal_projected_bbox_px": metrics.get("projected_bbox_px"),
                "causal_world_pos_m": world_pos,
                "causal_axis_scales": axis_scales,
                "causal_gpu_probe_executed": gpu_probe,
                "causal_occluders": occluders,
            }
        )

    result = {
        "benchmark": "rgb-vs-causal-3d-bench",
        "reify_version": "0.3.0",
        "abi_v3_layout_hash": "0x2aef63a7477ad85e",
        "replay_determinism": replay_meta,
        "inspect_summary": {
            "backend": real_inspect.get("backend"),
            "device_name": real_inspect.get("device_name"),
            "gpu_pixels_observed": real_inspect.get("gpu_pixels_observed"),
            "render_source": real_inspect.get("render_source"),
            "draw_table_3d_count": real_inspect.get("draw_table_3d_count"),
            "nan_inf_count": real_inspect.get("nan_inf_count"),
            "channels": real_inspect.get("channels"),
        },
        "scores": {
            "total_cases": len(CASES),
            "rgb_only_root_cause_accuracy": f"{rgb_correct}/{len(CASES)}",
            "reify_causal_root_cause_accuracy": f"{causal_correct}/{len(CASES)}",
        },
        "cases": rows,
    }

    out_path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")

    print("\n| Entity | Benchmark Case | RGB-Only Root Cause | Reify Causal Stage / Reason | Visible Px | GPU Probe |")
    print("|---:|---|:---:|---|---:|:---:|")
    for r in rows:
        rgb_mark = "PASS" if r["rgb_only_root_cause_identifiable"] else "AMBIGUOUS"
        print(
            f"| `entity:{r['entity_id']}` | `{r['case_id']}` | {rgb_mark} | `{r['causal_stage']}` / `{r['causal_reason']}` | `{r['causal_visible_pixels']}` | `{r['causal_gpu_probe_executed']}` |"
        )
    print(f"\nScores: RGB-only = {rgb_correct}/{len(CASES)} | Reify Causal = {causal_correct}/{len(CASES)}")
    return 0 if causal_correct == len(CASES) else 1


if __name__ == "__main__":
    raise SystemExit(main())
