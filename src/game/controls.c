/* The game's side of the touch controls (touch.c): which screen is up, the control type, the flashlight.
 * Silent Hill 3's addresses, found in this exe by the byte patterns ThirteenAG's SilentHill3.WidescreenFix
 * (Camera.ixx, Menu.ixx; MIT) uses, and read in the generated code (the private build repo's research notes):
 *   0x712C100  the player object's pointer (0 before a game is loaded)
 *   0x81FAB5   the render mode: 2 while an in-engine cutscene plays
 *   0xBCC218   the pause menu's state (sub_005E8270 / sub_005E88B0): 0 when it isn't up
 *   0x72C780   the frame's width and, at 0x72C784, height (sub_004168E0 / sub_004168F0): the menus scale the
 *              cursor from them into their 512-wide space (sub_00600920)
 *   0x70E66CD  the control type the game moves by (sub_0060CC90 returns it): 0 the original "3D" tank
 *              controls, 1 the "2D" ones, where the stick points where Heather goes from the camera's view */
#include "../runtime/rt.h"
#include "../runtime/host.h"
#include <math.h>
#include <string.h>

#define PLAYER_PTR   0x0712C100u
#define RENDER_MODE  0x0081FAB5u
#define PAUSE_STATE  0x00BCC218u
#define CONTROL_TYPE 0x070E66CDu

static int classic, chosen;  /* chosen: the touch tray decides (iOS); elsewhere the game's own setting stands */

void controls_set_classic(int on) {
    classic = !!on;
    chosen = 1;
    rt_log("controls: %s", classic ? "classic (3D)" : "modern (2D)");
}

/* Game thread, once per presented frame (d3d8.c): holds the tray's choice, so the game's options can't undo it. */
static void frame_rate_tick(void);
/* ---- a probe for the flashlight's switch (not found in the code yet) ----
 * Each press of the touch overlay's LIGHT (touch.c calls game_light_pressed) is followed, 45 frames later, by a
 * snapshot of the exe's globals past its code, the big table at 0x07000000 and the start of the heap. Snapshots
 * after odd and after even presses are kept apart; a byte stays a candidate while it reads the same after every
 * press of one parity and differs between the two, the way a light switch does. sh3.log gets the count and the
 * first candidates after each press ("light probe"), so six or so presses while walking narrow it down. */
#include <stdlib.h>
static volatile int light_presses;
void game_light_pressed(void) { light_presses++; }
extern uint32_t g_xbox_code_hi;  /* rt_core.c: the end of the exe's code */
#define N_PROBE 3
static void light_probe_tick(void) {
    static int seen, wait, have[2], started, failed;
    static uint32_t lo[N_PROBE], len[N_PROBE], total;
    static uint8_t *snap[2], *cand;  /* snap[parity]: the areas end to end; cand: a bit a byte */
    if (!rt_game_loaded || failed) return;
    if (light_presses != seen) { seen = light_presses, wait = 45; return; }
    if (!wait || --wait) return;
    if (!started) {
        uint32_t il, ih, hl, hh;
        rt_mem_extent(&il, &ih, &hl, &hh);
        uint32_t want[N_PROBE][2] = {{g_xbox_code_hi, 0x00E00000u}, {0x07000000u, 0x07400000u}, {hl, hl + 0x01000000u}};
        for (int i = 0; i < N_PROBE; i++) {
            uint32_t a = want[i][0], z = want[i][1];
            uint32_t top = i < 2 ? ih : hh;
            if (a < il && i < 2) a = il;
            if (z > top) z = top;
            lo[i] = a, len[i] = z > a ? z - a : 0, total += len[i];
        }
        snap[0] = malloc(total), snap[1] = malloc(total), cand = malloc(total / 8 + 1);
        if (!snap[0] || !snap[1] || !cand) { failed = 1; rt_log("light probe: no memory for %u bytes", total * 2); return; }
        memset(cand, 0xFF, total / 8 + 1);
        started = 1;
        rt_log("light probe: watching %u bytes (%08X+%X, %08X+%X, %08X+%X)", total, lo[0], len[0], lo[1], len[1], lo[2], len[2]);
    }
    int par = seen & 1;
    uint8_t *same = snap[par], *other = snap[!par];
    uint32_t n_cand = 0, o = 0;
    char line[640];
    int n = snprintf(line, sizeof line, "light probe (press %d):", seen);
    for (int i = 0; i < N_PROBE; i++) {
        const uint8_t *now = GPTR(lo[i]);
        for (uint32_t k = 0; k < len[i]; k++, o++) {
            uint8_t v = now[k];
            if (cand[o >> 3] & (1 << (o & 7))) {
                int keep = (!have[par] || same[o] == v) && (!have[!par] || other[o] != v);
                if (!keep) cand[o >> 3] &= ~(1 << (o & 7));
                else if (have[0] || have[1]) {
                    if (have[!par] && ++n_cand <= 40 && n < (int)sizeof line - 24)
                        n += snprintf(line + n, sizeof line - n, " %X:%d/%d", lo[i] + k, other[o], v);
                }
            }
            same[o] = v;
        }
    }
    have[par] = 1;
    if (have[!par]) rt_log("%s (%u left)", line, n_cand);
    else rt_log("light probe (press %d): first snapshot", seen);
}

void controls_tick(void) {
    light_probe_tick();
    frame_rate_tick();
    if (!chosen || !rt_game_loaded || !MEM32(PLAYER_PTR)) return;
    uint8_t want = classic ? 0 : 1;
    if (MEM8(CONTROL_TYPE) != want) MEM8(CONTROL_TYPE) = want;
}

/* The flashlight for LIGHT's picture: 0 none yet (hidden), 1 off, 2 on. SH3's switch and whether Heather has
 * the light aren't found yet, so it shows, drawn off (its button still toggles the light). */
int game_flashlight_on(void) { return rt_game_loaded && MEM32(PLAYER_PTR) ? 1 : 0; }

/* Before the game is loaded (the launcher draws the overlay too) none of its memory is there to read. */
int game_screen(void) {
    if (!rt_game_loaded) return SCREEN_MENU;
    if (MEM8(PAUSE_STATE)) return SCREEN_PAUSE;
    if (!MEM32(PLAYER_PTR)) return SCREEN_MENU;  /* the title, the main menu, options, loading a save */
    if (MEM8(RENDER_MODE) == 2) return SCREEN_CUTSCENE;
    return SCREEN_PLAY;
}

/* The pause menu takes the mouse (its rows are hit boxes), so a tap there is a click (user32.c); nothing here. */
int game_pause_tap(float y480) { (void)y480; return 0; }

int game_frame_size(int *w, int *h) {
    if (!rt_game_loaded) return 0;
    *w = (int)MEM32(0x0072C780u), *h = (int)MEM32(0x0072C784u);
    return *w > 0 && *h > 0 && *w <= 8192 && *h <= 8192;
}

/* Heather is somewhere in the game (not the title or its menus): the top row's game buttons show. */
int game_in_world(void) { return rt_game_loaded && MEM32(PLAYER_PTR) != 0; }

/* RATE in the touch tray (60 by default on iOS). Unlike SH2, the PC Silent Hill 3 runs at 60 itself: its frame
 * pacing (sub_0041B2C0) aims for the smaller of the display's rate (0x72C7E8) and its cap (0x72C790, 60 when 0),
 * and steps the game by the time each frame took. tools/patch_exe.py holds it at a steady 60 (FusionFix's fix);
 * RATE 30 sets the cap to 30, for a cooler phone. The cap is held every frame, as the game's settings may write it. */
#define FRAME_CAP 0x0072C790u
static int frame_rate;  /* 0: the game's own */
int game_set_frame_rate(int fps) {
    if (fps == 30 || fps == 60) frame_rate = fps;
    return 1;
}
static void frame_rate_tick(void) {
    if (frame_rate && rt_game_loaded && MEM32(FRAME_CAP) != (uint32_t)frame_rate) {
        MEM32(FRAME_CAP) = frame_rate;
        rt_log("controls: %d fps", frame_rate);
    }
}

/* Heather's head and the way she faces, in the world (y down), for the camera's selfies (runtime/camera.c): the
 * player object's position (+0, her feet) and yaw (+0x14), from SilentHill3.FusionFix's Camera.ixx. Her head is
 * 1.6 m above her feet (the game's units are 2 mm). */
int game_player_head(float head[3], float facing[3]) {
    if (!rt_game_loaded) return 0;
    uint32_t p = MEM32(PLAYER_PTR);
    if (p < 0x10000u || (uint64_t)p + 0x200 > host_arena_bytes) return 0;
    float yaw = MEMF(p + 0x14);
    head[0] = MEMF(p), head[1] = MEMF(p + 4) - 1.6f * 500.0f, head[2] = MEMF(p + 8);
    facing[0] = sinf(yaw), facing[1] = 0, facing[2] = cosf(yaw);
    return isfinite(head[0]) && isfinite(head[1]) && isfinite(head[2]) && isfinite(yaw);
}
