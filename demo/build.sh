#!/usr/bin/env bash
# Builds the stormsynth browser demo into demo/dist/ (Emscripten standalone wasm + static files).
#   ./demo/build.sh            build
# Needs Emscripten (EMSDK_VERSION below). Finds it on PATH, else in $EMSDK or ~/emsdk.
# Fails if the gzipped site is larger than 1 MB.
set -euo pipefail

EMSDK_VERSION="4.0.10"          # keep in sync with .github/workflows/pages.yml
MAX_GZ_BYTES=1048576

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$HERE"
DIST="$HERE/dist"

# ---- locate em++ -------------------------------------------------------------------------------
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) WIN=1; EMXX="em++.bat" ;; *) WIN=0; EMXX="em++" ;; esac
if ! command -v "$EMXX" >/dev/null 2>&1; then
  ED="${EMSDK:-$HOME/emsdk}"
  if [ -d "$ED/upstream/emscripten" ]; then
    export EMSDK="$ED"
    export EM_CONFIG="${EM_CONFIG:-$ED/.emscripten}"
    PATH="$ED:$ED/upstream/emscripten:$ED/upstream/bin:$PATH"
    for d in "$ED"/node/*/bin "$ED"/node/* "$ED"/python/*; do [ -d "$d" ] && PATH="$d:$PATH"; done
    export PATH
  fi
fi
if ! command -v "$EMXX" >/dev/null 2>&1; then
  echo "error: $EMXX not found. Install emsdk $EMSDK_VERSION (see demo/README.md) or put it on PATH." >&2
  exit 1
fi
FOUND_VER="$("$EMXX" --version | head -n1 | sed -E 's/.* ([0-9]+\.[0-9]+\.[0-9]+).*/\1/')"
echo "using $EMXX $FOUND_VER (pinned: $EMSDK_VERSION)"
[ "$FOUND_VER" = "$EMSDK_VERSION" ] || echo "warning: Emscripten version differs from the pinned $EMSDK_VERSION" >&2

# ---- build -------------------------------------------------------------------------------------
rm -f "$DIST"/*.html "$DIST"/*.css "$DIST"/*.js "$DIST"/*.wasm "$DIST"/.nojekyll 2>/dev/null || true
mkdir -p "$DIST"

EXPORTS="_storm_create,_storm_destroy,_storm_set_sample_rate,_storm_reset,_storm_version,_storm_set_preset,\
_storm_set_default_fade,_storm_set_macro,_storm_get_macro,_storm_get_macro_target,_storm_set_param,_storm_get_param,\
_storm_get_param_target,_storm_set_muffle,_storm_set_duck,_storm_set_master_gain,_storm_trigger_thunder,\
_storm_set_thunder_auto,_storm_render,_storm_idle,_storm_serialize,_storm_deserialize,_storm_preset_count,\
_storm_preset_name,_storm_preset_description,_storm_preset_from_name,_storm_param_count,_storm_param_info,\
_storm_macro_count,_storm_macro_info,_storm_demo_audio,_storm_demo_audio_frames,_storm_demo_text,\
_storm_demo_text_capacity"

"$EMXX" -O3 -std=c++17 -fno-exceptions -fno-rtti -DNDEBUG -Wall -I../include src/wasm_entry.cpp \
  -o "$DIST/stormsynth.wasm" \
  -sSTANDALONE_WASM --no-entry -sFILESYSTEM=0 \
  -sINITIAL_MEMORY=2097152 -sALLOW_MEMORY_GROWTH=0 -sSTACK_SIZE=131072 -sMALLOC=emmalloc \
  "-sEXPORTED_FUNCTIONS=$EXPORTS"

cp web/index.html web/style.css web/app.js web/engine.js web/format.js web/worklet.js web/wavworker.js "$DIST/"
: > "$DIST/.nojekyll"

# ---- sizes -------------------------------------------------------------------------------------
total=0
printf '\n%-18s %10s %10s\n' file raw gzip
for f in "$DIST"/*.html "$DIST"/*.css "$DIST"/*.js "$DIST"/*.wasm; do
  raw=$(wc -c < "$f"); gz=$(gzip -9 -c "$f" | wc -c)
  printf '%-18s %10d %10d\n' "$(basename "$f")" "$raw" "$gz"
  total=$((total + gz))
done
printf '%-18s %10s %10d  (%d KB)\n' TOTAL '' "$total" $((total / 1024))
if [ "$total" -gt "$MAX_GZ_BYTES" ]; then
  echo "error: gzipped demo is $total bytes, over the $MAX_GZ_BYTES byte (1 MB) budget" >&2
  exit 1
fi
echo "ok: demo built in $DIST (serve with: python -m http.server -d demo/dist)"
