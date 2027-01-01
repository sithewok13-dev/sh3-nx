#!/bin/sh
# Builds tests/touch_sound_test.c with src/runtime/touch_sound.c and runs it on SDL's dummy audio driver, which
# (like iOS) allows one sound output.   tests/run-touch-sound-test.sh [out-dir]
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build/touch-sound-test}
mkdir -p "$OUT"
${CC:-cc} -std=gnu17 -O1 -g -DSH2_TOUCH ${SANITIZE:+-fsanitize=$SANITIZE} -I"$ROOT/third_party/xboxrecomp/templates/runtime" \
    "$ROOT/tests/touch_sound_test.c" "$ROOT/src/runtime/touch_sound.c" -o "$OUT/touch-sound-test" \
    $(pkg-config --cflags --libs sdl2) -lm
SDL_AUDIODRIVER=dummy "$OUT/touch-sound-test"
