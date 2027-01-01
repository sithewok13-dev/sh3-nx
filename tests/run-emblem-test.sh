#!/bin/sh
# game/emblem.c (CHEAT's ICON pictures) against made-up game files (no game data): an arc.arc index naming data/tmp/czGB.tex in the archive
# bgcz, and a bgcz.arc whose seventh texture is 512x1024 BGRA with the crop square red and its corner green.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$ROOT/build/emblem-test
rm -rf "$OUT" && mkdir -p "$OUT/game/data"
python3 - "$OUT/game/data" <<'PY'
import gzip, struct, sys
d = sys.argv[1]
def ent(t, body):
    body += b'\0'; body += b'\0' * ((-len(body) - 4) % 2)
    return struct.pack('<HH', t, 4 + len(body)) + body
idx = b'\x17\x04\x03\x20' + b'\0' * 12
idx += ent(2, struct.pack('<I', 1) + b'tex') + ent(3, struct.pack('<HH', 0, 0) + b'data/x.pic')
idx += ent(2, struct.pack('<I', 3) + b'bgcz')
for i, n in enumerate([b'data/bg/cz/a.sdb', b'data/tmp/cz11.map', b'data/tmp/czGB.tex']):
    idx += ent(3, struct.pack('<HH', i, 2) + n)
open(d + '/arc.arc', 'wb').write(gzip.compress(idx))
def tex(w, h, fmt, px): return struct.pack('<IIHHBBH', 0xFFFFFFFF, 0, w, h, fmt, 0x50, 0) + b'\0' * 16 + px
f = struct.pack('<IIII', 0xFFFFFFFF, 0, 0x20, 0) + b'\0' * 16
for k in range(6): f += tex(8, 8, 0x20, b'\x10' * 256)
px = bytearray(512 * 1024 * 4)
row = bytes([10, 20, 200, 128]) * 256
for y in range(256, 512): px[4 * (y * 512 + 24):4 * (y * 512 + 280)] = row
px[4 * (256 * 512 + 24):4 * (256 * 512 + 24) + 4] = bytes([0, 255, 0, 128])
f += tex(512, 1024, 0x20, bytes(px))
at = 16 + 3 * 16
arc = struct.pack('<IIII', 0x20030507, 3, at, 0)
arc += b''.join(struct.pack('<IIII', o, 0, s, s) for o, s in [(at, 100), (at + 100, 100), (at + 200, len(f))])
open(d + '/bgcz.arc', 'wb').write(arc + b'x' * 200 + f)
PY
cat > "$OUT/t.c" <<'C'
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
void rt_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
int game_cheat_image(int which, unsigned char **rgba, int *w, int *h);
int main(int argc, char **argv) {
    unsigned char *p; int w, h, fails = 0;
    if (argc < 2 || chdir(argv[1])) return 2;
#define CHECK(what, ok) do { int o_ = (ok); printf("  %s  %s\n", o_ ? "ok  " : "FAIL", what); fails += !o_; } while (0)
    CHECK("ICON 1: the picture is found", game_cheat_image(0, &p, &w, &h));
    if (fails) return 1;
    const unsigned char *m = p + 4 * (64 * w + 64);
    CHECK("128 x 128", w == 128 && h == 128);
    CHECK("BGRA becomes RGBA, opaque", m[0] == 200 && m[1] == 20 && m[2] == 10 && m[3] == 255);
    CHECK("the crop starts at (24, 256): its green corner shows", p[1] > 20);
    unsigned char *q;
    CHECK("ICON 4: the same as a shape, white, its plain middle clear", game_cheat_image(3, &q, &w, &h) &&
          q[4 * (64 * w + 64)] == 255 && q[4 * (64 * w + 64) + 3] == 0 && q[3] > 0);
    free(p), free(q);  /* the caller owns the pictures (a leak check runs this under LeakSanitizer) */
    CHECK("ICON 2: its textures aren't 512 x 512 here, so nothing", !game_cheat_image(1, &q, &w, &h));
    CHECK("ICON 3: no pic.arc here, so nothing", !game_cheat_image(2, &q, &w, &h));
    puts(fails ? "FAILED" : "PASS");
    return fails != 0;
}
C
sed -e 's|#include "../runtime/rt.h"|#include <stdint.h>\nvoid rt_log(const char *, ...);|' "$ROOT/src/game/emblem.c" > "$OUT/emblem.c"
${CC:-cc} -std=gnu17 -O1 "$OUT/t.c" "$OUT/emblem.c" -lz -lm -o "$OUT/emblem-test"
"$OUT/emblem-test" "$OUT/game"
mkdir -p "$OUT/none" && ! "$OUT/emblem-test" "$OUT/none" >/dev/null && echo "  ok    no game files: no picture (the label stays)"
