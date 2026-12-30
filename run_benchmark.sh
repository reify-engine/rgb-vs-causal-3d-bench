#!/usr/bin/env bash
# run_benchmark.sh — Reproduce rgb-vs-causal-3d-bench in ~60 seconds with Reify v0.3.0
#
# Usage:
#   ./run_benchmark.sh [--reify <path/to/reify>] [--sdk <path/to/reify-sdk>] [--out <dir>]

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REIFY_CMD="${REIFY_BIN:-reify}"
SDK_PREFIX=""
OUT_DIR=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --reify) REIFY_CMD="${2:?}"; shift 2 ;;
    --sdk) SDK_PREFIX="${2:?}"; shift 2 ;;
    --out) OUT_DIR="${2:?}"; shift 2 ;;
    -h|--help)
      echo "Usage: ./run_benchmark.sh [--reify <bin>] [--sdk <sdk-prefix>] [--out <dir>]"
      exit 0
      ;;
    *) echo "Unknown flag: $1" >&2; exit 2 ;;
  esac
done

if ! command -v "$REIFY_CMD" >/dev/null 2>&1 && [[ ! -x "$REIFY_CMD" ]]; then
  echo "ERROR: reify binary not found. Install Reify v0.3.0 first:" >&2
  echo "  brew install reify-engine/tap/reify" >&2
  echo "  # or: curl -fsSL https://reify-engine.dev/install.sh | sh" >&2
  exit 1
fi

WORK_DIR="${OUT_DIR:-$(mktemp -d)}"
mkdir -p "$WORK_DIR/artifacts"
BUILD_DIR="$WORK_DIR/build"

# Reify v0.3.0 ships 0 bundled regional fonts (100% SDK universality).
# Auto-detect a standard OS UTF-8 .ttf if REIFY_FONT_PATH is unset.
if [[ -z "${REIFY_FONT_PATH:-}" ]]; then
  for candidate in \
    /System/Library/Fonts/Supplemental/Arial.ttf \
    /System/Library/Fonts/SFNS.ttf \
    /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf \
    /usr/share/fonts/TTF/DejaVuSans.ttf \
    /usr/share/fonts/liberation/LiberationSans-Regular.ttf; do
    if [[ -f "$candidate" ]]; then
      export REIFY_FONT_PATH="$candidate"
      break
    fi
  done
fi

echo "[1/5] Checking Reify CLI version..."
"$REIFY_CMD" --version > "$WORK_DIR/artifacts/reify_version.json"

echo "[2/5] Building C++23 ABI v3 benchmark plugin (0 external assets)..."
BUILD_ARGS=(build --project "$SCRIPT_DIR" --build-dir "$BUILD_DIR" --config Release --jobs 4)
if [[ -n "$SDK_PREFIX" ]]; then
  BUILD_ARGS+=(--sdk "$SDK_PREFIX")
fi
"$REIFY_CMD" "${BUILD_ARGS[@]}"

EXT="$([[ "$(uname -s)" == "Darwin" ]] && echo dylib || echo so)"
PLUGIN="$BUILD_DIR/bin/librgb_vs_causal_3d_bench.${EXT}"
if [[ ! -f "$PLUGIN" ]]; then
  echo "ERROR: expected built plugin at $PLUGIN" >&2
  exit 1
fi

echo "[3/5] Verifying 0-bit deterministic replay (bot run == replay run)..."
"$REIFY_CMD" run --game "$PLUGIN" --mode bot --seed 20261230 --ticks 60 --record "$WORK_DIR/artifacts/bench.aei3" > "$WORK_DIR/artifacts/run_bot.json"
"$REIFY_CMD" run --game "$PLUGIN" --mode replay --seed 20261230 --ticks 60 --input "$WORK_DIR/artifacts/bench.aei3" > "$WORK_DIR/artifacts/run_replay.json"

python3 - "$WORK_DIR/artifacts/run_bot.json" "$WORK_DIR/artifacts/run_replay.json" "$WORK_DIR/artifacts/replay_check.json" <<'PY'
import json, pathlib, sys
bot = json.loads(pathlib.Path(sys.argv[1]).read_text())
rep = json.loads(pathlib.Path(sys.argv[2]).read_text())
h_bot = bot.get("state_chain_sha256") or bot.get("final_state_hash")
h_rep = rep.get("state_chain_sha256") or rep.get("final_state_hash")
match = (h_bot is not None and h_bot == h_rep)
out = {"state_chain_sha256_bot": h_bot, "state_chain_sha256_replay": h_rep, "zero_bit_match": match}
pathlib.Path(sys.argv[3]).write_text(json.dumps(out, indent=2) + "\n")
if not match:
    print("FAIL: replay hash mismatch!", out, file=sys.stderr)
    sys.exit(1)
print(f"  0-bit replay verified: {h_bot}")
PY

echo '[4/5] Running native GPU reify inspect (rgba8 + depth + 32-bit object_id + shadow_mask)...'
"$REIFY_CMD" inspect \
  --game "$PLUGIN" \
  --assets "$SCRIPT_DIR/scene_manifest.json" \
  --tier T1 --tick 1 --seed 20261230 --width 640 --height 360 \
  --out "$WORK_DIR/artifacts/inspect_out" \
  > "$WORK_DIR/artifacts/inspect_stdout.json"

echo '[5/5] Running reverse-causal reify why-invisible across all 6 target entities (42..47)...'
for eid in 42 43 44 45 46 47; do
  "$REIFY_CMD" why-invisible \
    --game "$PLUGIN" \
    --target "entity:${eid}" \
    --assets "$SCRIPT_DIR/scene_manifest.json" \
    --tier T1 --tick 1 --seed 20261230 --width 640 --height 360 \
    --out "$WORK_DIR/artifacts/why_entity_${eid}.json" \
    > /dev/null
done

python3 "$SCRIPT_DIR/evaluate_rgb_vs_causal.py" "$WORK_DIR/artifacts" "$WORK_DIR/benchmark_results.json"
echo "Done. Full JSON report written to: $WORK_DIR/benchmark_results.json"
