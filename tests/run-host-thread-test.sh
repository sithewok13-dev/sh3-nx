#!/bin/sh
# Builds tests/host_thread_test.c (src/runtime/host.c's threads) with AddressSanitizer and LeakSanitizer and
# runs it: a thread's memory left behind when it ends fails the run. Skipped where the compiler has no ASan.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build/host-thread-test}
mkdir -p "$OUT"
CC=${CC:-cc}
SAN="-fsanitize=address,undefined"
echo 'int main(void){return 0;}' > "$OUT/san.c"
if ! $CC $SAN "$OUT/san.c" -o "$OUT/san" 2>/dev/null; then echo "SKIP: no AddressSanitizer here"; exit 0; fi
$CC -std=gnu17 -O1 -g -Wall -Wno-unused-function $SAN -I"$ROOT/third_party/xboxrecomp/templates/runtime" \
    "$ROOT/tests/host_thread_test.c" -o "$OUT/host-thread-test" $(pkg-config --cflags sdl2) -lpthread
# A thread's HostThread record (and its wake pipe) stays on purpose: kernel32's thread handle may still use it
# after the thread ends. What must not stay is anything else, such as the signal stack.
echo "leak:new_thread" > "$OUT/lsan.supp"
ASAN_OPTIONS=detect_leaks=1 LSAN_OPTIONS=suppressions="$OUT/lsan.supp" "$OUT/host-thread-test"
