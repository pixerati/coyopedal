#!/usr/bin/env bash
# Builds desktop/public/audition.wasm: the pedal's DSP for the desktop app's
# audition player. Needs the Emscripten SDK (emcc on PATH).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/desktop/public/audition.wasm"
TMP="$ROOT/build/audition"
mkdir -p "$(dirname "$OUT")" "$TMP"
DEFS=(-DCOYOPEDAL_PEDAL_BLOCK_FRAMES=64 -DCOYOPEDAL_PEDAL_S3_SPLIT_LAYER=8 -DCJSON_NESTING_LIMIT=32)
INC=(-I"$ROOT/src" -I"$ROOT/src/audio/nam" -I"$ROOT/src/native/storage" -I"$ROOT/src/native/ui"
  -I"$ROOT/web/board_shims" -I"$ROOT/third_party/cjson")
emcc -O3 -msimd128 "${DEFS[@]}" "${INC[@]}" -c "$ROOT/src/audio/nam/runtime_allocation_plan.c" -o "$TMP/plan.o"
emcc -O3 -msimd128 "${DEFS[@]}" "${INC[@]}" -c "$ROOT/third_party/cjson/cJSON.c" -o "$TMP/cjson.o"
em++ -O3 -std=c++20 -msimd128 -fno-exceptions "${DEFS[@]}" "${INC[@]}" \
  "$ROOT/desktop/engine/audition.cpp" \
  "$ROOT/src/audio/processor.cpp" "$ROOT/src/audio/effects.cpp" \
  "$ROOT/src/audio/nam/nam_a2_full_s3_native.cpp" \
  "$ROOT/src/native/storage/nam_json.cpp" \
  "$TMP/plan.o" "$TMP/cjson.o" \
  --no-entry -sSTANDALONE_WASM=1 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=67108864 \
  -sEXPORTED_FUNCTIONS=_au_malloc,_au_free,_au_error,_au_block_frames,_au_prepared_bytes,_au_init,_au_prepare,_au_check,_au_load,_au_set_param,_au_set_enabled,_au_set_route,_au_set_amp,_au_set_amp_on,_au_set_engaged,_au_process \
  -o "$OUT"
echo "wrote $OUT ($(wc -c < "$OUT") bytes)"
