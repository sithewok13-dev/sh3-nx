#!/bin/sh
# Builds tests/dsound_test.c (DirectSound buffer lifetimes, src/win32/dsound.c) with AddressSanitizer and
# LeakSanitizer where the compiler has them, and runs it: no game files, no sound device.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build/dsound-test}
mkdir -p "$OUT"
CC=${CC:-cc}
SAN="-fsanitize=address,undefined -fno-sanitize=alignment"
echo 'int main(void){return 0;}' > "$OUT/san.c"
$CC $SAN "$OUT/san.c" -o "$OUT/san" 2>/dev/null || SAN=
$CC -std=gnu17 -O1 -g -Wall -Wno-unused-function -Wno-nonnull $SAN -include stdarg.h -I"$ROOT/third_party/xboxrecomp/templates/runtime" \
    "$ROOT/tests/dsound_test.c" -o "$OUT/dsound-test" $(pkg-config --cflags --libs sdl2) -lm
echo "leak:libdbus-1.so" > "$OUT/lsan.supp"  # SDL's D-Bus connection when a desktop is around: not ours
ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=1} LSAN_OPTIONS=suppressions="$OUT/lsan.supp" SDL_AUDIODRIVER=dummy "$OUT/dsound-test"
