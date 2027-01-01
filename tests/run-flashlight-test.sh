#!/bin/sh
# game/controls.c: LIGHT's picture from the game's two flashlight values (no game data). game_flashlight_state is
# cut out of controls.c and checked against the rule its comment gives: 0x712CA84 bit 2 has the light, and
# 0x712CABC bits 0-1 are 0 off, 1 on, 2 turning on, 3 turning off.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$ROOT/build/flashlight-test
rm -rf "$OUT" && mkdir -p "$OUT"
{ echo '#include <stdint.h>'
  awk '/^int game_flashlight_state\(/{p=1} p{print} p&&/^}/{exit}' "$ROOT/src/game/controls.c"
  cat <<'C'
#include <stdio.h>
int main(void) {
    int fails = 0;
#define CHECK(what, ok) do { int o_ = (ok); printf("  %s  %s\n", o_ ? "ok  " : "FAIL", what); fails += !o_; } while (0)
    CHECK("no light yet: hidden, whatever the state", game_flashlight_state(0, 1) == 0 && game_flashlight_state(0xFB, 2) == 0);
    CHECK("has it, off (0): drawn off", game_flashlight_state(4, 0) == 1);
    CHECK("on (1): drawn on", game_flashlight_state(4, 1) == 2);
    CHECK("turning on (2): drawn on", game_flashlight_state(4, 2) == 2);
    CHECK("turning off (3): drawn off", game_flashlight_state(4, 3) == 1);
    CHECK("other bits of both words ignored", game_flashlight_state(0xFF, 0xFFFD) == 2 && game_flashlight_state(0x07, 0xFFFC) == 1);
    puts(fails ? "FAILED" : "PASS");
    return fails != 0;
}
C
} > "$OUT/t.c"
grep -q game_flashlight_state "$OUT/t.c" || { echo "game_flashlight_state not found in controls.c"; exit 1; }
${CC:-cc} -std=gnu17 -O1 -Wall -Werror -fsanitize=address,undefined "$OUT/t.c" -o "$OUT/flashlight-test"
"$OUT/flashlight-test"
