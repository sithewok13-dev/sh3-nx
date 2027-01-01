#!/bin/sh
# Builds tests/heap_test.c with src/runtime/rt_core.c (the guest heap) and runs it.   tests/run-heap-test.sh [out-dir]
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build/heap-test}
mkdir -p "$OUT"
${CC:-cc} -std=gnu17 -O1 -g -w ${SANITIZE:+-fsanitize=$SANITIZE} -I"$ROOT/third_party/xboxrecomp/templates/runtime" \
    "$ROOT/tests/heap_test.c" "$ROOT/src/runtime/rt_core.c" -Dmain=rt_core_main -o "$OUT/heap-test" $(pkg-config --cflags --libs sdl2) -lpthread
"$OUT/heap-test" 2>/dev/null
