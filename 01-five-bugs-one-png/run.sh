#!/usr/bin/env bash
# Five visibility defects (seeds 1-4, 6) and one visible control (seed 5).
# Requires `reify` v0.3.0 on PATH, or set REIFY_BIN and REIFY_SDK.
# Set TIER=T1 (default) or TIER=T3 (Linux Vulkan multi-channel/RT tier).
set -euo pipefail
cd "$(dirname "$0")"

R="${REIFY_BIN:-reify}"
TIER="${TIER:-T1}"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT

"$R" build --project . --build-dir "$W/build" --config Release --jobs 4 ${REIFY_SDK:+--sdk "$REIFY_SDK"} > "$W/build.json"
EXT=$([ "$(uname -s)" = Darwin ] && echo dylib || echo so)
G="$W/build/bin/librgb_vs_causal_3d_bench.$EXT"

for n in 1 2 3 4 5 6; do
  A=(--game "$G" --assets "$PWD/scene_manifest.json" --tier "$TIER" --tick 1 --seed "$n" --width 1280 --height 720)
  "$R" inspect "${A[@]}" --out "$W/$n" > "$W/$n.inspect.json"
  "$R" why-invisible "${A[@]}" --target entity:42 --out "$W/$n.why.json" > /dev/null
done

python3 - "$W" "$TIER" <<'PY'
import hashlib, json, os, sys

w, tier = sys.argv[1], sys.argv[2]
H = {}
reasons = {}
for n in range(1, 7):
    p = f"{w}/{n}/inspect_rgb.png"
    if not os.path.exists(p):
        p = f"{w}/{n}/ch0_rgb.png"
    H[n] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    d = json.load(open(f"{w}/{n}.why.json"))
    reasons[n] = d["reason"]
    pos = d["metrics"].get("world_pos_m") or d["metrics"].get("sim_pos_m")
    print(f"[{tier}] seed={n} file={os.path.basename(p)} sha256={H[n]} reason={d['reason']} visible_pixels={d['visible_pixels']} pos={pos}")

if tier == "T1":
    ok = len({H[n] for n in (1, 2, 3, 4, 6)}) == 1 and H[5] != H[1]
    print("PASS: five defects produced one byte-identical PNG; control differs" if ok else "FAIL")
    sys.exit(0 if ok else 1)
else:
    print(f"INFO: {tier} multi-channel inspection completed; check depth/shadow/packed_id channel hashes in inspect.json")
PY
