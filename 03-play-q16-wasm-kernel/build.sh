#!/usr/bin/env bash
# Builds native C++23 verifiers, optionally builds WASM via Emscripten (BUILD_WASM=1)
# or fetches the SHA-256-verified production WASM from https://reify-engine.dev/play/,
# and proves 0-bit parity between native C++23 and WASM32 + 120-char URL replay (0x706ec1091abd576b).
set -euo pipefail
cd "$(dirname "$0")"

CXX="${CXX:-clang++}"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT

EXPECTED_WASM_SHA256="82a8eb165bf9670689f4d17d3bb338b22195e0f0a7b779ee989fbe6ef9e91058"

echo "=== 1. Compiling Native C++23 Q16.16 Kernel ($(uname -s) $(uname -m)) ==="
"$CXX" -std=c++23 -O3 -fno-exceptions -fno-rtti src/verify_url_cli.cpp src/reify_multiverse.cpp -o "$W/verify_url_cli"
"$CXX" -std=c++23 -O3 -fno-exceptions -fno-rtti src/challenge_cli.cpp  src/reify_multiverse.cpp -o "$W/challenge_cli"
"$CXX" -std=c++23 -O3 -fno-exceptions -fno-rtti src/parity_cli.cpp     src/reify_multiverse.cpp -o "$W/parity_cli"

echo "=== 2. Verifying 120-Character URL Replay in Native C++23 (0x706ec1091abd576b) ==="
"$W/verify_url_cli"

if [ "${BUILD_WASM:-0}" = "1" ]; then
  echo "=== Building WASM32 from Source with Emscripten ==="
  mkdir -p wasm
  "${EMXX:-em++}" -std=c++23 -O3 -fno-exceptions -fno-rtti src/reify_multiverse.cpp -o wasm/reify_multiverse.js \
    -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createReifyMultiverse -sENVIRONMENT=web,node \
    -sFILESYSTEM=0 -sSTACK_SIZE=1MB -sEXPORTED_RUNTIME_METHODS=HEAPF32
  ls -l wasm/reify_multiverse.*
elif [ ! -f wasm/reify_multiverse.wasm ] && [ "${FETCH_LIVE_WASM:-1}" = "1" ]; then
  echo "=== Fetching Live Production WASM from https://reify-engine.dev/play/ (SHA-256 Verified) ==="
  mkdir -p wasm
  curl -fsSL "https://reify-engine.dev/play/reify_multiverse.js?v=82a8eb165b" -o wasm/reify_multiverse.js
  curl -fsSL "https://reify-engine.dev/play/reify_multiverse.wasm?v=82a8eb165b" -o wasm/reify_multiverse.wasm
  ACTUAL=$(shasum -a 256 wasm/reify_multiverse.wasm 2>/dev/null | awk '{print $1}' || sha256sum wasm/reify_multiverse.wasm | awk '{print $1}')
  if [ "$ACTUAL" != "$EXPECTED_WASM_SHA256" ]; then
    echo "FAIL: wasm SHA-256 mismatch: got $ACTUAL expected $EXPECTED_WASM_SHA256" >&2
    exit 1
  fi
  echo "Verified live WASM SHA-256: $ACTUAL (152,508 bytes / 47,814 bytes gzipped)"
fi

if command -v node >/dev/null 2>&1 && [ -f wasm/reify_multiverse.wasm ]; then
  echo "=== 3. Verifying 120-Character URL Replay in Node WASM32 ==="
  node ./verify_url_replay.mjs
  echo "=== 4. Native C++23 vs Live WASM32 16-Run Parity ==="
  "$W/challenge_cli" > "$W/native.txt"
  node ./challenge_wasm.mjs > "$W/wasm.txt"
  diff -u "$W/native.txt" "$W/wasm.txt"
  echo "PASS: 16/16 challenge runs 0-bit identical between native C++23 and WASM32"
fi
