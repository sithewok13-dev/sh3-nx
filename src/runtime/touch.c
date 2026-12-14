/* On-screen touch controls (iOS, or SH2_TOUCH with SH2_GLES to test them on Linux): the touch controls
 * standard of the other ports (jk-files docs/HOUSE_STYLE.md section 3), drawn with the Jedi Knight port's
 * renderer (touchUiDraw.c, touchUiRender_gl.c).
 *
 * The controls are a virtual SDL gamepad, pressing the game's default pad bindings (dinput.c's pad_defaults);
 * a real controller, once connected, takes over and the overlay hides. Touches arrive on the main thread
 * (ios.c's event watch), the overlay is drawn on the game thread over each presented frame (touch_draw).
 * Sizes are in points (the window's units on iOS), times in milliseconds.
 *
 *   left 42%     the move stick, where the thumb lands (radius 60, 30% dead zone):
 *                pushed 70 pt any way (past the ring), James runs, and keeps running whichever way the stick goes
 *                until the thumb lifts or comes back to the middle; a double arrow outside the ring shows it
 *   elsewhere    a drag looks (the right stick, with LT held: the search view); a quick tap is ACTION
 *   bottom right FIRE (aim and attack), AIM and ACTION round it; a drag on any of them looks too
 *   top left     MAP, ITEMS, the flashlight (its picture lit while the light is on)
 *                                      top right  MENU, the FPS readout left of it, CAMERA (when on) further left
 *   MENU         a tap pauses (or skips: the pad's Back); held 0.45 s, the tray opens under it:
 *                LOOK (the look speed), OPACITY, FPS, RATE, RES, CAM, CHEAT, CONTROLS, VIEW (FIXED: the game's cameras;
 *                FREE: a camera over her shoulder the look drag turns, sh3.c), and the app's version below;
 *                CAM held opens its options under it: PHOTO (GAME, BTNS or BOTH), SELFIE (1, 3 or 5), FREEZE
 *   CAMERA       (shown once CAM is on, as the Jedi Knight port's camera; camera.c does the frozen ones)
 *                tap: a photo (PHOTO: the game's picture, with the buttons, or one of each)
 *                hold 0.5 s: a selfie (the game freezes, the camera swings round in front of Heather, flash)
 *                slide down: freeze (drag to turn round, pinch to zoom, CAMERA for photos, MENU carries on)
 *                slide up: a sweep, five photos as the camera moves round; sideways: a burst, a photo every
 *                0.2 s while the finger stays down (up to 10). With FREEZE off, any slide is a burst
 * Off play (game_screen, game/controls.c) the cluster and the stick hide:
 *   cutscenes and movies   nothing shows; a tap skips (the pad's Back)
 *   the pause menu         a tap on Resume, Save Game... picks it; the arrows, OK and BACK work it too
 *   other menus            the arrows (the d-pad), OK (A) and BACK (B); a tap elsewhere is a mouse click where
 *                          the game takes the mouse (dinput.c), else OK
 *   the map, the items     the top row stays too (MAP and ITEMS close them) */
#if defined(SH2_IOS) || defined(SH2_TOUCH)
#include "rt.h"
#include "../d3d8/gl.h"
#include "touchUiDraw.h"
#include "touchUiRender_gl.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>

#ifdef SH2_IOS
const char *ios_build_stamp(void);  /* ios_build.m: "build 80 \xC2\xB7 Nov 9", or "build dev" */
#else
static const char *ios_build_stamp(void) { return "build dev"; }
#endif

/* ---- the standard's numbers ---- */
#define IDLE_ALPHA   0.65f  /* an untouched button; a touched one is at 1 */
#define SLOP         6.0f   /* a touch this near a button counts */
#define STICK_R      60.0f
#define KNOB_R       24.0f
#define STICK_DEAD   0.30f
#define STICK_SIDE   0.42f  /* of the width */
#define RUN_R        15.0f  /* the double arrow shown while running */
#define RUN_ON       70.0f  /* pushed this far (past the ring) any way, running */
#define LOOK_R       60.0f  /* a look drag this long is the right stick's full tilt */
#define FIRE_R       42.0f
#define ARC_DIST     115.0f
#define TOP_R        22.0f
#define TRAY_R       20.0f
#define TRAY_STEP    50.0f
#define MENU_HOLD    450
#define CHEAT_HOLD   500  /* the cheat's button, as the other ports': a hold, so a stray touch can't flip it */
#define TAP_MS       300
#define DRAG_LOOK    10.0f  /* a cluster button slid this far looks too */
#define FPS_PERIOD   500

/* the pad, numbered as SDL's buttons; the triggers are axes */
enum { P_A, P_B, P_X, P_Y, P_BACK, P_START, P_RT, P_LT, P_UP, P_DOWN, P_LEFT, P_RIGHT, N_PAD };
enum { B_FIRE, B_AIM, B_ACTION, B_LIGHT, B_MAP, B_ITEMS, B_MENU, B_CAMERA, B_CHEAT,
       B_UP, B_DOWN, B_LEFT, B_RIGHT, B_OK, B_BACK, N_BTN };
static const char *const btn_label[N_BTN] = {"FIRE", "AIM", "ACTION", "", "MAP", "ITEMS", "MENU", "CAMERA", "",
                                             "", "", "", "", "OK", "BACK"};
static const int btn_cluster[N_BTN] = {1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};  /* in the right thumb's cluster: drags look */
enum { T_SENS, T_OPACITY, T_FPS, T_RATE, T_RES, T_CAMERA, T_CHEAT, T_CHEAT_BTN, T_ICON, T_CONTROLS, T_VIEW, N_TRAY };
enum { O_PHOTO, O_SELFIES, O_FREEZE, N_OPTS };  /* CAM's options, under the tray */
static const int selfie_steps[] = {1, 3, 5};
#define CAM_HOLD     500   /* CAMERA held this long: a selfie */
#define CAM_SLIDE    24.0f /* slid this far: freeze, sweep or burst */
#define BURST_MS     200
#define BURST_MAX    10

static const float sens_steps[] = {0.5f, 0.75f, 1.0f};  /* SENS: the look stick's top speed */
static const float opacity_steps[] = {1.0f, 0.8f, 0.6f, 0.4f, 0.2f};

#define MAX_FINGERS 10
enum { F_NONE, F_BUTTON, F_STICK, F_LOOK, F_MENU, F_TRAY, F_TAP, F_ORBIT, F_FROZEN };  /* F_ORBIT: a freeze's drag */

typedef struct { float x, y, r; } Circle;

static struct {
    pthread_mutex_t mx;
    SDL_Joystick *joy;              /* the virtual pad, opened so its state can be set */
    SDL_JoystickID joy_id;
    float w, h, k;                  /* the window in points, and pixels per point */
    int pw, ph;                     /* in pixels */
    int visible;                    /* no real controller attached */
    atomic_int screen;              /* which screen the game is on (SCREEN_*): set by touch_draw */
    struct {
        SDL_FingerID id;
        int kind, idx;              /* idx: the button or tray button */
        float ox, oy, x, y, travel;
        Uint32 t0;                  /* SDL_GetTicks when it went down */
        int off;                    /* slid off a hold button: it does nothing any more */
    } f[MAX_FINGERS];
    int held[N_BTN];
    int tray;                       /* the tray is open */
    int tap_a;                      /* a quick tap off the controls confirms (touch_set_tap_confirm) */
    Uint32 a_release, back_release; /* a tap's A, MENU's Back: held until then (0: not held) */
    int tap_pending;                /* a quick tap the game has not taken yet (touch_take_tap) */
    float tap_x, tap_y;             /* where, in pixels */
    Uint32 tap_at;
    /* settings, kept in touch.cfg */
    int sens, opacity, show_fps, camera, classic, view;  /* view: VIEW is FREE */
    int icon, icon_loaded, hide_cheat;  /* hide_cheat: CHEAT's button left off the top row (BTN in the tray) */
    int icon_unused_;          /* ICON: which of CHEAT's pictures (game/emblem.c); which one is up, +1 */
    int rate30, res, res_started;  /* RATE: 30 instead of 60; RES 0-2 (as the game started: it applies at launch) */
    int shot;                       /* photos touch_draw takes of this frame: 1 the game's picture, 2 with the buttons */
    int shot_flash;                 /* the game's one is a selfie's: lit up as by a flash */
    int photo, selfies, freeze;     /* CAM's options: PHOTO (1 GAME, 2 BTNS, 3 BOTH), SELFIE (selfie_steps), FREEZE */
    int camopts;                    /* CAM's options are open under the tray */
    int burst, burst_n;             /* a burst: running while its finger is down, and how many so far */
    Uint32 burst_next;
    Uint32 flash_at, toast_at;      /* the last photo's white flash; its line ("Photo saved") */
    int toast_n;                    /* photos the line counts */
    int shutter;                    /* the shutter's sound to play once T.mx is let go */
    float fps;
    int sound;                      /* CHEAT's sound to play once T.mx is let go: 1 off, 2 on (0 none) */
    int runs;                       /* the stick is pushed onto the run marker */
    float run_x, run_y;             /* while running, the double arrow: just outside the ring, the way he runs */
    atomic_int world;               /* James is in the game (game_in_world): the top row's game buttons show */
    atomic_int light;               /* the flashlight: 0 not had yet, 1 off, 2 on (touch_draw reads the game) */
} T = {.mx = PTHREAD_MUTEX_INITIALIZER, .tap_a = 1, .sens = 1, .visible = 1, .res = 1, .photo = 1, .selfies = 1, .freeze = 1, .view = 2};

/* ---- settings ---- */
static void save_settings(void) {
    FILE *f = fopen("touch.cfg", "w");
    if (!f) return;
    fprintf(f, "look=%d\nopacity=%d\nfps=%d\ncamera=%d\nclassic=%d\nrate30=%d\nquality=%d\nphoto=%d\nselfies=%d\nfreeze=%d\ncamview=%d\nicon=%d\nhidecheat=%d\n",
            T.sens, T.opacity, T.show_fps, T.camera, T.classic, T.rate30, T.res, T.photo, T.selfies, T.freeze, T.view, T.icon, T.hide_cheat);
    fclose(f);
}
static void load_settings(void) {
    FILE *f = fopen("touch.cfg", "r");
    char line[64];
    while (f && fgets(line, sizeof line, f)) {
        int v;
        if (sscanf(line, "look=%d", &v) == 1 && v >= 0 && v < 3) T.sens = v;  /* (an older gyro sens= is ignored) */
        else if (sscanf(line, "opacity=%d", &v) == 1 && v >= 0 && v < 5) T.opacity = v;
        else if (sscanf(line, "fps=%d", &v) == 1) T.show_fps = !!v;
        else if (sscanf(line, "camera=%d", &v) == 1) T.camera = !!v;
        else if (sscanf(line, "classic=%d", &v) == 1) T.classic = !!v;
        else if (sscanf(line, "rate30=%d", &v) == 1) T.rate30 = !!v;
        /* RES is stored as quality= (an older res= is ignored, so everyone starts on the cooler HIGH default) */
        else if (sscanf(line, "quality=%d", &v) == 1 && v >= 0 && v <= 2) T.res = v;
        else if (sscanf(line, "photo=%d", &v) == 1 && v >= 1 && v <= 3) T.photo = v;
        else if (sscanf(line, "selfies=%d", &v) == 1 && v >= 0 && v <= 2) T.selfies = v;
        else if (sscanf(line, "freeze=%d", &v) == 1) T.freeze = !!v;
        /* VIEW: 0 FIXED, 1 SHOULDER, 2 BEHIND (the default); stored as camview=, so an older view= (FIXED by default then) is ignored */
        else if (sscanf(line, "camview=%d", &v) == 1 && v >= 0 && v <= 2) T.view = v;
        else if (sscanf(line, "icon=%d", &v) == 1 && v >= 0 && v < 6) T.icon = v;
        else if (sscanf(line, "hidecheat=%d", &v) == 1) T.hide_cheat = !!v;
    }
    if (f) fclose(f);
}

/* ---- layout, in points ---- */
static float inset_x(void) { return T.w > T.h * 1.8f ? 48.0f : 20.0f; }  /* rounded corners, the camera housing */

static Circle button_at(int b) {
    float W = T.w, H = T.h, ix = inset_x(), top = 14.0f + TOP_R;
    float fx = W - ix - FIRE_R - 6.0f, fy = H - 18.0f - FIRE_R;
    switch (b) {
    case B_FIRE: return (Circle){fx, fy, FIRE_R};
    /* round FIRE: AIM to the left, ACTION up and to the left */
    case B_AIM: return (Circle){fx - ARC_DIST, fy + 4.0f, 29.0f};
    case B_ACTION: return (Circle){fx - ARC_DIST * 0.62f, fy - ARC_DIST * 0.85f, 31.0f};
    case B_LIGHT: return (Circle){ix + TOP_R + 2 * (2 * TOP_R + 14.0f), top, TOP_R};
    case B_MAP: return (Circle){ix + TOP_R, top, TOP_R};
    case B_ITEMS: return (Circle){ix + TOP_R + 2 * TOP_R + 14.0f, top, TOP_R};
    case B_MENU: return (Circle){W - ix - TOP_R, top, TOP_R};
    case B_CHEAT: return (Circle){W - ix - TOP_R - 2 * TOP_R - 90.0f, top, TOP_R};
    case B_CAMERA: return (Circle){W - ix - TOP_R - 4 * TOP_R - 104.0f, top, TOP_R};
    /* the menus' d-pad, left of OK (in FIRE's place) with BACK above it */
    case B_OK: return (Circle){fx, fy, 36.0f};
    case B_BACK: return (Circle){fx, fy - 92.0f, 28.0f};
    case B_UP: return (Circle){fx - 150.0f, fy - 52.0f, 26.0f};
    case B_DOWN: return (Circle){fx - 150.0f, fy + 8.0f, 26.0f};
    case B_LEFT: return (Circle){fx - 205.0f, fy - 22.0f, 26.0f};
    case B_RIGHT: return (Circle){fx - 95.0f, fy - 22.0f, 26.0f};
    }
    return (Circle){0, 0, 0};
}
static Circle tray_at(int t) {
    Circle m = button_at(B_MENU);
    return (Circle){m.x - (N_TRAY - 1 - t) * TRAY_STEP, m.y + TOP_R + 16.0f + TRAY_R, TRAY_R};
}
static Circle opt_at(int o) {  /* CAM's options, in a row under the tray, CAM's own in the middle */
    Circle c = tray_at(T_CAMERA);
    return (Circle){c.x + (o - 1) * (TRAY_STEP + 8), c.y + 2 * TRAY_R + 30.0f, TRAY_R + 2};
}
static int shown(int b) {
    int cam = camera_state();
    if (cam == CAM_FREEZE) return b == B_CAMERA || b == B_MENU;  /* frozen: photos, and MENU to carry on */
    if (cam) return 0;  /* a selfie or a sweep: the picture only */
    int s = atomic_load(&T.screen);
    if (s == SCREEN_CUTSCENE || s == SCREEN_LOADING) return 0;  /* a tap there skips: nothing in the way */
    if (b >= B_UP) return s == SCREEN_MENU || s == SCREEN_PAUSE || s == SCREEN_GAME_MENU;  /* the menus' d-pad */
    if (b == B_MENU) return 1;
    if (s == SCREEN_MENU) return 0;  /* the main menu, options, saves: nothing of play */
    if (b == B_CAMERA) return T.camera;
    if (btn_cluster[b]) return s == SCREEN_PLAY;  /* the cluster: in play, whatever else */
    if (!atomic_load(&T.world)) return 0;  /* the title and its menus: none of the game's buttons */
    if (b == B_LIGHT) return atomic_load(&T.light) != 0;  /* 0: James has no flashlight yet */
    if (b == B_CHEAT) return !T.hide_cheat;  /* BTN in the tray (the tray's CHEAT works either way) */
    return 1;  /* MAP, ITEMS */
}

/* The nearest shown button within its radius and SLOP of (x, y), or -1. */
static int button_hit(float x, float y) {
    int best = -1;
    float bd = 1e9f;
    for (int b = 0; b < N_BTN; b++) {
        if (!shown(b)) continue;
        Circle c = button_at(b);
        float d = hypotf(x - c.x, y - c.y) - c.r;
        if (d < SLOP && d < bd) bd = d, best = b;
    }
    return best;
}
static int opt_hit(float x, float y) {
    for (int o = 0; o < N_OPTS; o++) {
        Circle c = opt_at(o);
        if (hypotf(x - c.x, y - c.y) < c.r + SLOP) return o;
    }
    return -1;
}
static int tray_hit(float x, float y) {
    for (int t = 0; t < N_TRAY; t++) {
        Circle c = tray_at(t);
        if (hypotf(x - c.x, y - c.y) < c.r + SLOP) return t;
    }
    return -1;
}

/* ---- the pad ---- */
static void set_button(int sdl_button, int on) { SDL_JoystickSetVirtualButton(T.joy, sdl_button, on); }

/* Stick tilt from a finger's offset: dead zone, rescaled to reach full at the edge. */
static void stick_tilt(float dx, float dy, float reach, float dead, float *ox, float *oy) {
    float len = hypotf(dx, dy) / reach;
    if (len < dead) { *ox = *oy = 0; return; }
    float s = (len > 1 ? 1 : (len - dead) / (1 - dead)) / (len * reach);
    *ox = dx * s, *oy = dy * s;
}

static int thumb_down(void) {
    for (int i = 0; i < MAX_FINGERS; i++)
        if (T.f[i].kind == F_STICK || T.f[i].kind == F_LOOK || (T.f[i].kind == F_BUTTON && btn_cluster[T.f[i].idx])) return 1;
    return 0;
}

/* Pushes the fingers' state into the virtual pad. Caller holds T.mx. */
static void apply(void) {
    if (!T.joy) return;
    int pad[N_PAD] = {0}, held[N_BTN] = {0};
    float lx = 0, ly = 0, rx = 0, ry = 0;
    int runs = 0, cam = camera_state();
    for (int i = 0; i < MAX_FINGERS && !cam; i++) {  /* the camera's freeze, selfies and sweeps: the pad rests */
        float dx = T.f[i].x - T.f[i].ox, dy = T.f[i].y - T.f[i].oy, tx, ty;
        switch (T.f[i].kind) {
        case F_STICK:
            stick_tilt(dx, dy, STICK_R, STICK_DEAD, &tx, &ty);
            lx = tx, ly = ty;
            /* run: hold X. Pushed past the ring (RUN_ON) in any direction starts it; then James runs whichever way
             * the stick points, until the thumb lifts or comes back to the middle */
            if ((T.runs && hypotf(dx, dy) >= STICK_R * STICK_DEAD) || hypotf(dx, dy) >= RUN_ON) {
                float d = hypotf(dx, dy);
                runs = 1, pad[P_X] = 1;
                T.run_x = T.f[i].ox + dx / d * (STICK_R + KNOB_R + RUN_R + 4), T.run_y = T.f[i].oy + dy / d * (STICK_R + KNOB_R + RUN_R + 4);
            }

            break;
        case F_LOOK: {
            /* gentle near the middle (the tilt squared), up to SENS's top speed at the ring */
            stick_tilt(dx, dy, LOOK_R, 0.05f, &tx, &ty);
            float m = hypotf(tx, ty) * sens_steps[T.sens];
            rx += tx * m, ry += ty * m;
            if (!T.view) pad[P_LT] = 1;  /* the game's cameras turn only in its search view, held on the pad's LT */
            break;
        }
        case F_BUTTON:
            held[T.f[i].idx] = 1;
            if (btn_cluster[T.f[i].idx] && T.f[i].travel > DRAG_LOOK) {
                stick_tilt(dx, dy, LOOK_R, 0.05f, &tx, &ty);
                rx += tx, ry += ty;
            }
            break;
        case F_MENU: held[B_MENU] = !T.f[i].off; break;
        }
    }
    rx = rx > 1 ? 1 : rx < -1 ? -1 : rx;
    ry = ry > 1 ? 1 : ry < -1 ? -1 : ry;
    for (int i = 0; i < MAX_FINGERS && cam; i++)
        if (T.f[i].kind == F_BUTTON || T.f[i].kind == F_MENU) held[T.f[i].kind == F_MENU ? B_MENU : T.f[i].idx] = 1;
    if (held[B_FIRE]) pad[P_RT] = pad[P_A] = 1;  /* FIRE: aim and attack */
    if (held[B_AIM]) pad[P_RT] = 1;
    if (held[B_ACTION]) pad[P_A] = 1;
    if (held[B_LIGHT]) pad[P_B] = 1;
    if (held[B_MAP]) pad[P_Y] = 1;
    if (held[B_ITEMS]) pad[P_START] = 1;
    T.runs = runs;
    if (held[B_OK]) pad[P_A] = 1;
    if (held[B_BACK]) pad[P_B] = 1;
    if (held[B_UP]) pad[P_UP] = 1;
    if (held[B_DOWN]) pad[P_DOWN] = 1;
    if (held[B_LEFT]) pad[P_LEFT] = 1;
    if (held[B_RIGHT]) pad[P_RIGHT] = 1;
    if (T.a_release) pad[P_A] = 1;
    if (T.back_release) pad[P_BACK] = 1;
    memcpy(T.held, held, sizeof held);
    if (cam) memset(pad, 0, sizeof pad), lx = ly = rx = ry = 0;
    set_button(SDL_CONTROLLER_BUTTON_A, pad[P_A]);
    set_button(SDL_CONTROLLER_BUTTON_B, pad[P_B]);
    set_button(SDL_CONTROLLER_BUTTON_X, pad[P_X]);
    set_button(SDL_CONTROLLER_BUTTON_Y, pad[P_Y]);
    set_button(SDL_CONTROLLER_BUTTON_BACK, pad[P_BACK]);
    set_button(SDL_CONTROLLER_BUTTON_DPAD_UP, pad[P_UP]);
    set_button(SDL_CONTROLLER_BUTTON_DPAD_DOWN, pad[P_DOWN]);
    set_button(SDL_CONTROLLER_BUTTON_DPAD_LEFT, pad[P_LEFT]);
    set_button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, pad[P_RIGHT]);
    set_button(SDL_CONTROLLER_BUTTON_START, pad[P_START]);
    /* a trigger rests at the axis's bottom: SDL maps -32768..32767 to 0..32767, so 0 would read as half pulled */
    SDL_JoystickSetVirtualAxis(T.joy, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, pad[P_RT] ? 32767 : -32768);
    SDL_JoystickSetVirtualAxis(T.joy, SDL_CONTROLLER_AXIS_TRIGGERLEFT, pad[P_LT] ? 32767 : -32768);
    SDL_JoystickSetVirtualAxis(T.joy, SDL_CONTROLLER_AXIS_LEFTX, (Sint16)(lx * 32767));
    SDL_JoystickSetVirtualAxis(T.joy, SDL_CONTROLLER_AXIS_LEFTY, (Sint16)(ly * 32767));
    SDL_JoystickSetVirtualAxis(T.joy, SDL_CONTROLLER_AXIS_RIGHTX, (Sint16)(rx * 32767));
    SDL_JoystickSetVirtualAxis(T.joy, SDL_CONTROLLER_AXIS_RIGHTY, (Sint16)(ry * 32767));
}

/* Real controllers attached (anything but our own pad): the overlay shows only without one. */
static void count_pads(void) {
    int real = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i) && SDL_JoystickGetDeviceInstanceID(i) != T.joy_id) real++;
    if (T.visible != !real) rt_log("touch: %s", real ? "a controller is attached, touch controls hidden" : "touch controls shown");
    T.visible = !real;
    if (real) memset(T.f, 0, sizeof T.f), T.tray = 0;
}

static void measure(void) {
    int ww = 0, wh = 0;
    SDL_GetWindowSize(rt_window, &ww, &wh);
    SDL_GL_GetDrawableSize(rt_window, &T.pw, &T.ph);
    if (ww <= 0 || wh <= 0) ww = T.pw, wh = T.ph;
    T.w = ww, T.h = wh, T.k = ww > 0 ? (float)T.pw / ww : 1;
}

/* Main thread, once the window is open: the virtual pad. Every SDL_GameControllerButton and axis, in SDL's
 * order, so SDL maps it as a standard gamepad and button i of the pad is SDL button i. */
void touch_init(void) {
    /* recursive: should an SDL call made while T.mx is held still post an event back into touch_event, it carries
     * on instead of hanging the main thread (touches would stop reaching the game) */
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&T.mx, &attr);
    pthread_mutexattr_destroy(&attr);
    load_settings();
    controls_set_classic(T.classic);
    game_set_free_camera(T.view);
    game_set_frame_rate(T.rate30 ? 30 : 60);
    T.res_started = T.res;
    SDL_VirtualJoystickDesc d;
    SDL_zero(d);
    d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    d.naxes = SDL_CONTROLLER_AXIS_MAX;
    d.nbuttons = SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1;
    d.axis_mask = (1u << SDL_CONTROLLER_AXIS_MAX) - 1;
    d.button_mask = (1u << d.nbuttons) - 1;
    d.name = "Touch controls";
    int idx = SDL_JoystickAttachVirtualEx(&d);
    if (idx < 0 || !(T.joy = SDL_JoystickOpen(idx))) { rt_log("touch: no virtual pad: %s", SDL_GetError()); return; }
    T.joy_id = SDL_JoystickInstanceID(T.joy);
    measure();
    count_pads();
    apply();  /* the triggers' resting value: a new virtual pad starts every axis at 0, half pulled for a trigger */
}

/* Is this SDL joystick index our own pad (dinput.c uses it to prefer a real one)? */
int touch_is_virtual_pad(int device_index) {
    return T.joy && SDL_JoystickGetDeviceInstanceID(device_index) == T.joy_id;
}

/* ---- the tray ---- */
/* Caller holds T.mx. The sound is played after it is let go (play_sound): opening the audio device posts SDL
 * events, which come straight back into touch_event through ios.c's event watch. */
static void toggle_cheat(void) {
    int on = !cheat_get();
    cheat_set(on);
    T.sound = on ? 2 : 1;
}
static void play_sound(void) {  /* without T.mx */
    pthread_mutex_lock(&T.mx);
    int s = T.sound;
    T.sound = 0;
    pthread_mutex_unlock(&T.mx);
    if (s) touch_sound_cheat(s == 2);
}

static void use_tray(int t) {
    switch (t) {
    case T_SENS: T.sens = (T.sens + 1) % 3; break;
    case T_OPACITY: T.opacity = (T.opacity + 1) % 5; break;
    case T_FPS: T.show_fps = !T.show_fps; T.tray = 0; break;
    case T_CAMERA: T.camera = !T.camera; T.tray = T.camopts = 0; break;  /* on letting go: held, it opens CAM's options */
    case T_CHEAT: toggle_cheat(); T.tray = 0; break;
    case T_CONTROLS: T.classic = !T.classic; controls_set_classic(T.classic); break;
    case T_VIEW: T.view = (T.view + 1) % 3; game_set_free_camera(T.view); break;  /* FIXED, SHOULDER, BEHIND */
    case T_ICON: T.icon = (T.icon + 1) % 6; break;
    case T_CHEAT_BTN: T.hide_cheat = !T.hide_cheat; break;  /* the picture changes at the next frame (load_cheat_image) */
    case T_RATE: if (game_set_frame_rate(T.rate30 ? 60 : 30) > 0) T.rate30 = !T.rate30; break;
    case T_RES: T.res = (T.res + 1) % 3; break;  /* the game's size is set as it starts: from the next launch */
    }
    save_settings();
}

static void use_opt(int o) {
    switch (o) {
    case O_PHOTO: T.photo = T.photo % 3 + 1; break;
    case O_SELFIES: T.selfies = (T.selfies + 1) % 3; break;
    case O_FREEZE: T.freeze = !T.freeze; break;
    }
    save_settings();
}

/* CAMERA slid CAM_SLIDE: down freezes, up sweeps, sideways bursts (any way a burst, with FREEZE off). */
static void camera_slide(float dx, float dy) {
    if (T.freeze && fabsf(dy) > fabsf(dx)) camera_start(dy > 0 ? CAM_FREEZE : CAM_SWEEP, 5);
    else T.burst = 1, T.burst_n = 0, T.burst_next = SDL_GetTicks();
}

/* A quick tap off the controls: the game takes it as a mouse click where a menu shows its cursor (dinput.c),
 * else as A (touch_tick, if nothing took it). */
static void tap(float x, float y) {
    if (!T.tap_a) return;
    T.tap_pending = 1;
    T.tap_x = x * T.k, T.tap_y = y * T.k;
    T.tap_at = SDL_GetTicks();
}

/* Main thread, for every SDL event (ios.c's event watch): touches and controllers coming and going. */
void touch_event(const SDL_Event *e) {
    /* Only what the controls need: nothing else takes T.mx (sensor readings, audio devices and the rest arrive
     * here too, some posted by SDL calls made while T.mx is held) */
    switch (e->type) {
    case SDL_CONTROLLERDEVICEADDED: case SDL_CONTROLLERDEVICEREMOVED: case SDL_JOYDEVICEADDED: case SDL_JOYDEVICEREMOVED:
    case SDL_WINDOWEVENT: case SDL_FINGERDOWN: case SDL_FINGERMOTION: case SDL_FINGERUP: break;
    default: return;
    }
    pthread_mutex_lock(&T.mx);
    switch (e->type) {
    case SDL_CONTROLLERDEVICEADDED: case SDL_CONTROLLERDEVICEREMOVED: case SDL_JOYDEVICEADDED: case SDL_JOYDEVICEREMOVED:
        count_pads();
        apply();
        break;
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) measure();
        break;
    case SDL_FINGERDOWN: case SDL_FINGERMOTION: case SDL_FINGERUP: {
        if (!T.visible || !T.w) break;
        float x = e->tfinger.x * T.w, y = e->tfinger.y * T.h;
        int slot = -1, free_slot = -1;
        for (int i = 0; i < MAX_FINGERS; i++) {
            if (T.f[i].kind != F_NONE && T.f[i].id == e->tfinger.fingerId) slot = i;
            if (T.f[i].kind == F_NONE && free_slot < 0) free_slot = i;
        }
        if (e->type == SDL_FINGERDOWN && slot < 0 && free_slot >= 0) {
            int kind = F_TAP, idx = 0, b;
            int cam = camera_state(), o;
            if (cam && cam != CAM_FREEZE) {
                kind = F_FROZEN;  /* a selfie or a sweep: nothing to touch */
            } else if (cam == CAM_FREEZE) {  /* frozen: CAMERA takes a photo, MENU carries on, a drag turns round */
                b = button_hit(x, y);
                kind = F_FROZEN;
                if (b == B_CAMERA) T.shot |= 1, kind = F_BUTTON, idx = b;
                else if (b == B_MENU) camera_stop(), kind = F_BUTTON, idx = b;
                else kind = F_ORBIT;
            } else if (T.tray) {  /* the tray's buttons; a touch anywhere else closes it, and does nothing more */
                int t = tray_hit(x, y);
                kind = F_TRAY, idx = t;
                if (T.camopts && (o = opt_hit(x, y)) >= 0) use_opt(o), idx = -1;
                else if (t == T_CAMERA) ;  /* on letting go, unless held: CAM's options */
                else if (t >= 0) use_tray(t);
                else T.tray = T.camopts = 0;
            } else if ((b = button_hit(x, y)) >= 0) {
                kind = b == B_MENU ? F_MENU : F_BUTTON, idx = b;
                if (b == B_LIGHT) game_light_pressed();
            } else if (atomic_load(&T.screen) == SCREEN_PLAY) {
                kind = x < T.w * STICK_SIDE ? F_STICK : F_LOOK;
                for (int i = 0; i < MAX_FINGERS; i++)  /* a second finger on the stick's side looks */
                    if (kind == F_STICK && T.f[i].kind == F_STICK) kind = F_LOOK;
                if (kind == F_STICK) T.runs = 0;
            }
            T.f[free_slot] = (typeof(T.f[0])){e->tfinger.fingerId, kind, idx, x, y, x, y, 0, SDL_GetTicks(), 0};
        } else if (slot >= 0 && e->type == SDL_FINGERMOTION) {
            float d = hypotf(x - T.f[slot].ox, y - T.f[slot].oy), px = T.f[slot].x, py = T.f[slot].y;
            if (d > T.f[slot].travel) T.f[slot].travel = d;
            if (T.f[slot].kind == F_ORBIT) {  /* one finger turns the camera round; two pinch to zoom */
                int other = -1;
                for (int i = 0; i < MAX_FINGERS; i++) if (i != slot && T.f[i].kind == F_ORBIT) other = i;
                if (other < 0) camera_orbit(x - px, y - py, T.w);
                else {
                    float before = hypotf(px - T.f[other].x, py - T.f[other].y), now = hypotf(x - T.f[other].x, y - T.f[other].y);
                    if (before > 1 && now > 1) camera_zoom(now / before);
                }
            }
            T.f[slot].x = x, T.f[slot].y = y;
            if (T.f[slot].kind == F_BUTTON && T.f[slot].idx == B_CAMERA && !T.f[slot].off && !camera_state() &&
                d > CAM_SLIDE) {
                camera_slide(x - T.f[slot].ox, y - T.f[slot].oy);
                T.f[slot].off = 1;  /* once a touch */
            }
            if (T.f[slot].kind == F_MENU || (T.f[slot].kind == F_BUTTON && T.f[slot].idx == B_CHEAT)) {
                Circle c = button_at(T.f[slot].idx);
                if (hypotf(x - c.x, y - c.y) > c.r + SLOP * 2) T.f[slot].off = 1;  /* slid off: neither tap nor tray */
            }
        } else if (slot >= 0 && e->type == SDL_FINGERUP) {
            int quick = SDL_GetTicks() - T.f[slot].t0 < TAP_MS && T.f[slot].travel < 0.04f * T.h + SLOP;
            if (T.f[slot].kind == F_MENU && !T.f[slot].off) T.back_release = SDL_GetTicks() + 120;  /* a tap: pause */
            if (T.f[slot].kind == F_BUTTON && T.f[slot].idx == B_CAMERA) {
                if (!T.f[slot].off && !camera_state()) T.shot |= T.photo;  /* a tap: PHOTO's photos */
                T.burst = 0;
            }
            if (T.f[slot].kind == F_TRAY && T.f[slot].idx == T_CAMERA && !T.f[slot].off) use_tray(T_CAMERA);
            if (quick && (T.f[slot].kind == F_LOOK || T.f[slot].kind == F_STICK || T.f[slot].kind == F_TAP))
                tap(T.f[slot].ox, T.f[slot].oy);
            T.f[slot].kind = F_NONE;
        }
        apply();
        break;
    }
    }
    pthread_mutex_unlock(&T.mx);
    play_sound();
}

/* Main thread, every pump (ios.c): MENU's hold and the presses a tap left held. */
void touch_tick(void) {
    pthread_mutex_lock(&T.mx);
    Uint32 now = SDL_GetTicks();
    int changed = 0;
    for (int i = 0; i < MAX_FINGERS; i++)
        if (T.f[i].kind == F_BUTTON && T.f[i].idx == B_CHEAT && !T.f[i].off && now - T.f[i].t0 >= CHEAT_HOLD) {
            toggle_cheat();
            T.f[i].off = 1;  /* once a hold */
        }
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (T.f[i].kind == F_BUTTON && T.f[i].idx == B_CAMERA && !T.f[i].off && !camera_state() &&
            now - T.f[i].t0 >= CAM_HOLD) {  /* held still: a selfie */
            camera_start(CAM_SELFIE, selfie_steps[T.selfies]);
            T.f[i].off = 1;
            changed = 1;
        }
        if (T.f[i].kind == F_TRAY && T.f[i].idx == T_CAMERA && !T.f[i].off && now - T.f[i].t0 >= MENU_HOLD)
            T.camopts = 1, T.f[i].off = 1;  /* CAM held: its options */
    }
    for (int i = 0; i < MAX_FINGERS; i++)
        if (T.f[i].kind == F_MENU && !T.f[i].off && now - T.f[i].t0 >= MENU_HOLD) {
            T.tray = 1;
            T.f[i].kind = F_TRAY, T.f[i].idx = -1;  /* held: the tray, not the pause */
            changed = 1;
        }
    if (T.tap_pending) {  /* a quick tap: what it does depends on the screen */
        int scr = atomic_load(&T.screen), menu = scr == SCREEN_MENU || scr == SCREEN_GAME_MENU || scr == SCREEN_PAUSE;
        if (!menu || SDL_TICKS_PASSED(now, T.tap_at + 150)) {  /* (in a menu the cursor takes it first: user32.c) */
            T.tap_pending = 0;
            changed = 1;
            if (scr == SCREEN_CUTSCENE) T.back_release = now + 120;  /* skip it */
            else if (scr == SCREEN_PAUSE) { if (T.ph && game_pause_tap(T.tap_y / T.ph * 480.0f)) T.a_release = now + 90; }
            else if (scr != SCREEN_LOADING) T.a_release = now + 90;  /* ACTION in play; OK in a menu nothing took */
        }
    }
    if (T.a_release && SDL_TICKS_PASSED(now, T.a_release)) T.a_release = 0, changed = 1;
    if (T.back_release && SDL_TICKS_PASSED(now, T.back_release)) T.back_release = 0, changed = 1;
    if (changed) apply();
    pthread_mutex_unlock(&T.mx);
    play_sound();
}

/* Game thread (the mouse's GetDeviceData): takes a pending tap, in pixels of the drawable. */
int touch_take_tap(float *x, float *y, int *w, int *h) {
    pthread_mutex_lock(&T.mx);
    int got = T.tap_pending;
    if (got) { *x = T.tap_x, *y = T.tap_y, *w = T.pw, *h = T.ph; T.tap_pending = 0; }
    pthread_mutex_unlock(&T.mx);
    return got;
}

/* Game thread: a tap the game had no cursor for confirms, as A. */
void touch_press_a(void) {
    pthread_mutex_lock(&T.mx);
    T.a_release = SDL_GetTicks() + 90;
    apply();
    pthread_mutex_unlock(&T.mx);
}

/* The launcher handles its own taps (it knows where its items are): it turns tap-to-confirm off meanwhile. */
void touch_set_tap_confirm(int on) {
    pthread_mutex_lock(&T.mx);
    T.tap_a = on;
    pthread_mutex_unlock(&T.mx);
}

/* For the tests: a control's center, in pixels (b < 0: tray button -b-1). */
int touch_running(float *x, float *y) {
    pthread_mutex_lock(&T.mx);
    int r = T.runs;
    *x = T.run_x * T.k, *y = T.run_y * T.k;
    pthread_mutex_unlock(&T.mx);
    return r;
}

void touch_control_center(int b, float *x, float *y) {
    pthread_mutex_lock(&T.mx);
    Circle c = b >= 0 ? button_at(b) : tray_at(-b - 1);
    *x = c.x * T.k, *y = c.y * T.k;
    pthread_mutex_unlock(&T.mx);
}

/* ---- the overlay (game thread) ---- */
static touchUiDrawList dl;
static const touchUiColor blue = {0.47f, 0.78f, 1.0f, 1.0f};  /* #78C7FF: holds and lit toggles */

/* The build stamp, one line centred on x: the label font is ASCII, so its middle dot is drawn as a dot */
static void draw_build_stamp(float x, float y, float size, touchUiColor c) {
    const char *s = ios_build_stamp(), *dot = strstr(s, " \xC2\xB7 ");
    if (!dot) {
        touchUiDraw_Text(&dl, s, x, y, size, 1.0f, c);
        return;
    }
    char a[32];
    snprintf(a, sizeof a, "%.*s", (int)(dot - s), s);
    const char *b = dot + 4;
    float wa, wb, gap = size * 0.28f, r = size * 0.075f;
    touchUiDraw_MeasureText(a, size, 1.0f, &wa, NULL);
    touchUiDraw_MeasureText(b, size, 1.0f, &wb, NULL);
    float left = x - (wa + 3 * gap + wb) / 2;
    touchUiDraw_Text(&dl, a, left + wa / 2, y, size, 1.0f, c);
    touchUiDraw_Circle(&dl, left + wa + 1.5f * gap, y + size * 0.075f, r, c, 0, touchUi_Clear());
    touchUiDraw_Text(&dl, b, left + wa + 3 * gap + wb / 2, y, size, 1.0f, c);
}

static void draw_button(Circle c, const char *label, int held, int lit, float alpha, float size) {
    dl.alpha = alpha * (held ? 1.0f : IDLE_ALPHA);
    touchUiDraw_Circle(&dl, c.x, c.y, c.r, held ? touchUi_White(0.35f) : touchUi_Black(0.35f), 2.0f,
                       lit ? blue : touchUi_White(0.85f));
    touchUiDraw_Text(&dl, label, c.x, c.y, size, 1.0f, lit ? blue : touchUi_White(0.95f));
}

/* LIGHT: a flashlight, its lens to the upper right; on, its beam is out and it is lit blue. */
/* LIGHT: a flashlight lying level, lens to the right, no ring. On: warm, the lens lit and a soft cone of light
 * out of it. Off: grey, the lens dark. (Hidden until James has one: shown().) */
static void draw_flashlight(Circle c, int held, int on, float alpha) {
    const float k = 1.55f;                                   /* drawn in a 40 x 20 box, then scaled */
    float x = c.x + 2.0f * k, y = c.y;  /* the lamp centred on the button, the beam out to its right */
    #define X(v) (x + (v) * k)
    #define Y(v) (y + (v) * k)
    touchUiColor body = on ? touchUi_Rgba(0.93f, 0.91f, 0.86f, 1.0f) : touchUi_White(0.62f);
    touchUiColor grip = on ? touchUi_Rgba(0.5f, 0.48f, 0.45f, 1.0f) : touchUi_White(0.32f);
    if (on)  /* the light: a cone out of the lens, brighter toward its middle, fading as it spreads */
        for (int i = 0; i < 4; i++) {
            float len = 26 - 4.5f * i, half = 12 - 2.6f * i;
            float cone[] = {X(9.5f), Y(-4.5f + 0.8f * i), X(9.5f + len), Y(-half), X(9.5f + len), Y(half), X(9.5f), Y(4.5f - 0.8f * i)};
            dl.alpha = alpha * 0.16f;
            touchUiDraw_Polygon(&dl, cone, 4, touchUi_Rgba(1.0f, 0.93f, 0.6f, 1.0f));
        }
    dl.alpha = alpha * (held || on ? 1.0f : 0.85f);
    touchUiDraw_RRect(&dl, X(-15), Y(-3.5f), 17 * k, 7 * k, 2.5f * k, body, 0, touchUi_Clear());  /* the handle */
    for (int i = 0; i < 3; i++) touchUiDraw_Line(&dl, X(-12 + 4.0f * i), Y(-2.3f), X(-12 + 4.0f * i), Y(2.3f), 1.3f, grip);
    float head[] = {X(1), Y(-3.5f), X(8), Y(-6.5f), X(8), Y(6.5f), X(1), Y(3.5f)};
    touchUiDraw_Polygon(&dl, head, 4, body);
    touchUiDraw_RRect(&dl, X(7.5f), Y(-6.5f), 2.5f * k, 13 * k, 1, on ? touchUi_Rgba(1.0f, 0.97f, 0.78f, 1.0f) : touchUi_Black(0.7f),
                      0, touchUi_Clear());  /* the lens */
    touchUiDraw_RRect(&dl, X(-6), Y(-5.3f), 3 * k, 2.2f * k, 0.8f, on ? touchUi_Rgba(0.92f, 0.28f, 0.2f, 1.0f) : grip, 0,
                      touchUi_Clear());  /* the switch, red while on */
    #undef X
    #undef Y
}

/* The menus' arrows: a button with a triangle pointing its way. */
static void draw_arrow(Circle c, int dir, int held, float alpha) {
    draw_button(c, "", held, 0, alpha, 10);
    static const float d[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
    float dx = d[dir][0], dy = d[dir][1], r = c.r * 0.42f;
    float tri[] = {c.x + dx * r, c.y + dy * r, c.x - dx * r * 0.6f - dy * r, c.y - dy * r * 0.6f + dx * r,
                   c.x - dx * r * 0.6f + dy * r, c.y - dy * r * 0.6f - dx * r};
    touchUiDraw_Polygon(&dl, tri, 3, touchUi_White(0.95f));
}

/* CAMERA: a camera, its lens in the middle and the flash up in its corner; lit blue while bursting. */
static void draw_camera(Circle c, int held, int lit, float alpha) {
    draw_button(c, "", held, lit, alpha, 8);
    touchUiColor ink = lit ? blue : touchUi_White(0.95f), none = touchUi_Rgba(0, 0, 0, 0);
    float w = c.r * 1.05f, h = c.r * 0.7f, x = c.x - w / 2, y = c.y - h / 2 + 1.5f;
    touchUiDraw_RRect(&dl, x + w * 0.2f, y - 3.5f, w * 0.3f, 4.5f, 1.2f, ink, 0, touchUi_Clear());  /* the viewfinder */
    touchUiDraw_RRect(&dl, x, y, w, h, 3.0f, none, 1.6f, ink);
    touchUiDraw_Circle(&dl, c.x, y + h / 2, h * 0.32f, none, 1.6f, ink);
    touchUiDraw_Circle(&dl, x + w - 4.0f, y + 3.5f, 1.3f, ink, 0, ink);
}

/* CHEAT's picture, read once from the game files when the game is up (game thread, GL context current) */
/* CHEAT's picture (ICON), read from the game files once the game is up, again when ICON changes (game thread, GL
 * context current) */
static void load_cheat_image(void) {
    if (!rt_game_loaded || T.icon_loaded == T.icon + 1) return;
    T.icon_loaded = T.icon + 1;
    unsigned char *px;
    int w, h;
    if (game_cheat_image(T.icon, &px, &w, &h)) {
        touchUiRender_SetImage(px, w, h);
        free(px);
    } else
        touchUiRender_SetImage(NULL, 0, 0);
}

static void build(Uint32 now) {
    load_cheat_image();
    touchUiDraw_Begin(&dl);
    float alpha = opacity_steps[T.opacity];
    int cursor = atomic_load(&T.screen) != SCREEN_PLAY;
    char label[64];
    for (int b = 0; b < N_BTN; b++) {
        if (!shown(b)) continue;
        Circle c = button_at(b);
        float size = c.r >= 40 ? 15.0f : c.r >= 28 ? (strlen(btn_label[b]) > 4 ? 10.0f : 11.5f) : 8.5f;
        if (b == B_LIGHT) draw_flashlight(c, T.held[b], atomic_load(&T.light) == 2, alpha);
        else if (b == B_CHEAT) {
            if (touchUiRender_HasImage()) {  /* the game's own seal (game/emblem.c): dimmed off, full and red-ringed on */
                int on = cheat_get();
                dl.alpha = alpha * (T.held[b] || on ? 1.0f : IDLE_ALPHA);
                touchUiDraw_Circle(&dl, c.x, c.y, c.r, on ? touchUi_Rgba(0.55f, 0.05f, 0.04f, 0.45f) : touchUi_Black(0.35f), 0, touchUi_Clear());
                /* on: its own colours (the shapes red); off: grey, as a button that isn't lit */
                touchUiDraw_Image(&dl, c.x, c.y, c.r - 1.5f,
                                  T.icon >= 3 ? (on ? touchUi_Rgba(0.95f, 0.25f, 0.2f, 1.0f) : touchUi_White(0.7f))
                                              : (on ? touchUi_White(1.0f) : touchUi_Rgba(0.75f, 0.75f, 0.75f, 0.9f)));
                if (!on) dl.aItems[dl.numItems - 1].bRound = 1;  /* (the renderer greys it) */
                touchUiDraw_Circle(&dl, c.x, c.y, c.r, touchUi_Clear(), 2.0f,
                                   on ? touchUi_Rgba(0.75f, 0.10f, 0.08f, 1.0f) : touchUi_White(0.85f));
            } else
                draw_button(c, "CHEAT", T.held[b], cheat_get(), alpha, 8.5f);  /* the game files gave no picture */
        }
        else if (b == B_CAMERA) draw_camera(c, T.held[b], T.burst, camera_state() == CAM_FREEZE ? 1.0f : alpha);
        else if (b == B_MENU && camera_state() == CAM_FREEZE) {  /* frozen: an X, to carry on */
            draw_button(c, "", T.held[b], 0, 1.0f, 8);
            float r = c.r * 0.42f;
            touchUiDraw_Line(&dl, c.x - r, c.y - r, c.x + r, c.y + r, 2.5f, touchUi_White(0.95f));
            touchUiDraw_Line(&dl, c.x - r, c.y + r, c.x + r, c.y - r, 2.5f, touchUi_White(0.95f));
        }
        else if (b >= B_UP && b <= B_RIGHT) draw_arrow(c, b - B_UP, T.held[b], alpha);
        else draw_button(c, btn_label[b], T.held[b], 0, alpha, size);
    }
    /* CAMERA's hold ring (a selfie), and how many a burst has taken */
    for (int i = 0; i < MAX_FINGERS; i++)
        if (T.f[i].kind == F_BUTTON && T.f[i].idx == B_CAMERA && !T.f[i].off && !camera_state() && now - T.f[i].t0 > 120) {
            Circle c = button_at(B_CAMERA);
            float p = (float)(now - T.f[i].t0) / CAM_HOLD;
            dl.alpha = 1;
            touchUiDraw_Arc(&dl, c.x, c.y, c.r + 4, 3.0f, 0, 6.2831853f * (p > 1 ? 1 : p), 1, blue);
        }
    if (T.burst && T.burst_n) {
        Circle c = button_at(B_CAMERA);
        snprintf(label, sizeof label, "%d", T.burst_n);
        dl.alpha = 1;
        touchUiDraw_Text(&dl, label, c.x - c.r - 14.0f, c.y, 13.0f, 1.0f, blue);
    }
    /* frozen: how it works, along the bottom */
    if (camera_state() == CAM_FREEZE) {
        dl.alpha = 1;
        touchUiDraw_RRect(&dl, T.w / 2 - 230, T.h - 40, 460, 26, 13, touchUi_Black(0.5f), 0, touchUi_Clear());
        touchUiDraw_Text(&dl, "FROZEN  -  drag to move round  -  pinch to zoom  -  CAMERA: photo  -  X: carry on",
                         T.w / 2, T.h - 27, 9.0f, 1.0f, touchUi_White(0.9f));
    }
    /* the last photo: a white flash, then a line saying it's saved */
    if (T.flash_at && now - T.flash_at < 250) {
        dl.alpha = 0.7f * (1 - (now - T.flash_at) / 250.0f);
        touchUiDraw_RRect(&dl, 0, 0, T.w, T.h, 0, touchUi_White(1), 0, touchUi_Clear());
    }
    if (T.toast_at && now - T.toast_at < 1500 && !(camera_state() && camera_state() != CAM_FREEZE)) {
        Circle c = button_at(B_MENU);
        if (T.toast_n == 1) snprintf(label, sizeof label, "Photo saved");
        else snprintf(label, sizeof label, "%d photos saved", T.toast_n);
        dl.alpha = 1;
        touchUiDraw_Text(&dl, label, c.x - 150.0f, c.y + c.r + 22.0f, 10.0f, 1.0f, touchUi_White(0.9f));
    }
    /* MENU's and CHEAT's hold rings */
    for (int i = 0; i < MAX_FINGERS; i++)
        if ((T.f[i].kind == F_MENU || (T.f[i].kind == F_BUTTON && T.f[i].idx == B_CHEAT)) && !T.f[i].off) {
            Circle c = button_at(T.f[i].kind == F_MENU ? B_MENU : B_CHEAT);
            float p = (float)(now - T.f[i].t0) / (T.f[i].kind == F_MENU ? MENU_HOLD : CHEAT_HOLD);
            dl.alpha = 1;
            touchUiDraw_Arc(&dl, c.x, c.y, c.r + 4, 3.0f, 0, 6.2831853f * (p > 1 ? 1 : p), 1, blue);
        }
    /* the stick, where the thumb is */
    for (int i = 0; i < MAX_FINGERS && !cursor; i++) {
        if (T.f[i].kind != F_STICK) continue;
        float ox = T.f[i].ox, oy = T.f[i].oy, dx = T.f[i].x - ox, dy = T.f[i].y - oy, len = hypotf(dx, dy);
        if (len > STICK_R) dx *= STICK_R / len, dy *= STICK_R / len;
        /* the ring and the knob under the thumb; while running, the ring lights and a double arrow sits just
         * outside it, pointing the way James runs */
        int lit = T.runs;
        dl.alpha = alpha;
        touchUiDraw_Circle(&dl, ox, oy, STICK_R, touchUi_White(0.08f), 1.5f, lit ? blue : touchUi_White(0.45f));
        touchUiDraw_Circle(&dl, ox + dx, oy + dy, KNOB_R, touchUi_White(0.30f), 1.5f, touchUi_White(0.45f));
        if (lit) {
            float fx = T.run_x - ox, fy = T.run_y - oy, d = hypotf(fx, fy);
            fx /= d, fy /= d;  /* forward, and (-fy, fx) across */
            touchUiDraw_Circle(&dl, T.run_x, T.run_y, RUN_R, touchUi_Rgba(0.47f, 0.78f, 1.0f, 0.55f), 1.5f, touchUi_White(0.85f));
            for (int j = 0; j < 2; j++) {
                float tip = 5.5f - 5.5f * j;  /* along forward: the two chevrons' points */
                float px = T.run_x + fx * tip, py = T.run_y + fy * tip;
                float bx = px - fx * 5, by = py - fy * 5;
                touchUiDraw_Line(&dl, bx - fy * 6, by + fx * 6, px, py, 2.0f, touchUi_White(1));
                touchUiDraw_Line(&dl, px, py, bx + fy * 6, by - fx * 6, 2.0f, touchUi_White(1));
            }
        }
    }
    /* the look stick, while a thumb drags to look: where it landed, the knob following it */
    for (int i = 0; i < MAX_FINGERS && !cursor; i++) {
        if (T.f[i].kind != F_LOOK) continue;
        float ox = T.f[i].ox, oy = T.f[i].oy, dx = T.f[i].x - ox, dy = T.f[i].y - oy, len = hypotf(dx, dy);
        if (len > LOOK_R) dx *= LOOK_R / len, dy *= LOOK_R / len;
        dl.alpha = alpha;
        touchUiDraw_Circle(&dl, ox, oy, LOOK_R, touchUi_White(0.08f), 1.5f, touchUi_White(0.45f));
        touchUiDraw_Circle(&dl, ox + dx, oy + dy, KNOB_R, touchUi_White(0.30f), 1.5f, touchUi_White(0.45f));
    }
    if (T.show_fps) {
        Circle m = button_at(B_MENU);
        snprintf(label, sizeof label, "%d FPS", (int)(T.fps + 0.5f));
        dl.alpha = 1;
        touchUiDraw_Text(&dl, label, m.x - m.r - 34.0f, m.y, 11.0f, 1.0f, touchUi_White(0.85f));
    }
    if (T.tray) {
        dl.alpha = 1;
        Circle first = tray_at(0), last = tray_at(N_TRAY - 1);
        touchUiDraw_RRect(&dl, first.x - TRAY_R - 8, first.y - TRAY_R - 8, last.x - first.x + 2 * TRAY_R + 16, 2 * TRAY_R + 16,
                          TRAY_R + 8, touchUi_Black(0.55f), 0, touchUi_Clear());
        for (int t = 0; t < N_TRAY; t++) {
            int lit = 0, dim = 0;
            switch (t) {
            case T_SENS: { static const char *const n[] = {"SLOW", "MED", "FAST"}; snprintf(label, sizeof label, "LOOK\n%s", n[T.sens]); break; }
            case T_OPACITY: snprintf(label, sizeof label, "OPAC\n%d%%", (int)(opacity_steps[T.opacity] * 100)); break;
            case T_FPS: snprintf(label, sizeof label, "FPS"); lit = T.show_fps; break;
            case T_CAMERA: snprintf(label, sizeof label, "CAM"); lit = T.camera; break;
            case T_CHEAT: snprintf(label, sizeof label, "CHEAT\n%s", cheat_get() ? "ON" : "OFF"); lit = cheat_get(); break;
            case T_CONTROLS: snprintf(label, sizeof label, "CTRL\n%s", T.classic ? "CLASSIC" : "MODERN"); break;
            case T_VIEW: {
                static const char *const views[3] = {"FIXED", "SHLDR", "BEHIND"};
                snprintf(label, sizeof label, "VIEW\n%s", views[T.view]); lit = T.view != 0;
                break;
            }
            case T_ICON: snprintf(label, sizeof label, "ICON\n%d", T.icon + 1); dim = !touchUiRender_HasImage() || T.hide_cheat; break;
            case T_CHEAT_BTN: snprintf(label, sizeof label, "CHEAT\n%s", T.hide_cheat ? "HIDDEN" : "SHOWN"); lit = !T.hide_cheat; break;
            case T_RATE: {
                int can = game_set_frame_rate(0) >= 0;
                snprintf(label, sizeof label, "RATE\n%d", T.rate30 || !can ? 30 : 60); lit = !T.rate30 && can; dim = !can;
                break;
            }
            case T_RES: {
                static const char *const names[] = {"FULL", "HIGH", "BAL"};
                snprintf(label, sizeof label, "RES\n%s%s", names[T.res], T.res != T.res_started ? "*" : "");
                break;
            }
            }
            draw_button(tray_at(t), label, 0, lit, dim ? 0.5f : 1.0f, 6.5f);
        }
        if (T.camopts) {
            Circle a = opt_at(0), z = opt_at(N_OPTS - 1);
            dl.alpha = 1;
            touchUiDraw_RRect(&dl, a.x - a.r - 8, a.y - a.r - 8, z.x - a.x + 2 * a.r + 16, 2 * a.r + 16, a.r + 8,
                              touchUi_Black(0.6f), 0, touchUi_Clear());
            static const char *const photo[] = {"", "GAME", "BTNS", "BOTH"};
            for (int o = 0; o < N_OPTS; o++) {
                if (o == O_PHOTO) snprintf(label, sizeof label, "PHOTO\n%s", photo[T.photo]);
                else if (o == O_SELFIES) snprintf(label, sizeof label, "SELFIE\n%d", selfie_steps[T.selfies]);
                else snprintf(label, sizeof label, "FREEZE\n%s", T.freeze ? "ON" : "OFF");
                draw_button(opt_at(o), label, 0, o == O_FREEZE && T.freeze, 1.0f, 6.5f);
            }
        }
        dl.alpha = 1;
        draw_build_stamp((first.x + last.x) / 2, first.y + TRAY_R + 14, 11.0f, touchUi_White(0.45f));
        if (!T.camopts)
            touchUiDraw_Text(&dl, T.res != T.res_started ? "port by cutarev  -  RES: restart the app to apply" : "port by cutarev",
                             (first.x + last.x) / 2, first.y + TRAY_R + 28, 8.0f, 1.0f, touchUi_White(0.45f));
    }
}

#ifndef SH2_IOS
/* Elsewhere (the tests), CAMERA's photos are PPM files in the game folder; iOS saves them to Photos. */
__attribute__((weak)) void touch_save_photo(const unsigned char *rgba, int w, int h) {
    static int n;
    char path[64];
    snprintf(path, sizeof path, "photo-%d.ppm", n++);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) fwrite(rgba + 4 * i, 1, 3, f);
    fclose(f);
}
#endif

/* A selfie's flash: the dark lifted most, the light hardly (Silent Hill is dark: a camera's flash at arm's length
 * lights up the faces and leaves the far fog). */
static void lift(unsigned char *px, int n) {
    static unsigned char curve[256];
    if (!curve[255])
        for (int i = 0; i < 256; i++) curve[i] = (unsigned char)(255.0f * powf(i / 255.0f, 0.62f) + 0.5f);
    for (int i = 0; i < n; i++) px[4 * i] = curve[px[4 * i]], px[4 * i + 1] = curve[px[4 * i + 1]], px[4 * i + 2] = curve[px[4 * i + 2]];
}

/* Game thread, over each presented frame: the overlay, and CAMERA's photos. */
void touch_draw(void) {
    static Uint32 fps_at;
    static int frames;
    Uint32 now = SDL_GetTicks();
    frames++;
    if (now - fps_at >= FPS_PERIOD) {
        T.fps = frames * 1000.0f / (now - fps_at ? now - fps_at : 1);
        frames = 0, fps_at = now;
    }
    atomic_store(&T.screen, game_screen());
    atomic_store(&T.light, game_flashlight_on());
    atomic_store(&T.world, game_in_world());
    pthread_mutex_lock(&T.mx);
    if (!T.visible || !T.pw) { T.shot = 0; pthread_mutex_unlock(&T.mx); return; }
    /* a burst's next photo, while its finger stays down (always the game's picture) */
    if (T.burst && T.burst_n < BURST_MAX && SDL_TICKS_PASSED(now, T.burst_next))
        T.shot |= 1, T.burst_n++, T.burst_next = now + BURST_MS;
    int shot = T.shot, flash = T.shot_flash, pw = T.pw, ph = T.ph;
    float k = T.k;
    T.shot = T.shot_flash = 0;
    if (shot) {
        int n = (shot & 1) + (shot >> 1 & 1);
        T.toast_n = T.toast_at && now - T.toast_at < 1500 ? T.toast_n + n : n;
        T.toast_at = now;
    }
    pthread_mutex_unlock(&T.mx);
    GLuint fbo = gl_screen_fbo();
    if (shot & 1) {  /* CAMERA: the frame as the game drew it (a selfie's lit up as by a flash) */
        unsigned char *px = touchUiRender_ReadRGBA(fbo, pw, ph);
        if (px && flash) lift(px, pw * ph);
        if (px) touch_save_photo(px, pw, ph), free(px);
    }
    if (shot) touch_sound_shutter();
    pthread_mutex_lock(&T.mx);
    if (shot && (flash || !camera_state())) T.flash_at = now;  /* (a sweep's photos go by without one) */
    build(now);
    pthread_mutex_unlock(&T.mx);
    touchUiRender_Draw(&dl, fbo, pw, ph, k);
    if (shot & 2) {  /* then as it shows, with the buttons */
        unsigned char *px = touchUiRender_ReadRGBA(fbo, pw, ph);
        if (px) touch_save_photo(px, pw, ph), free(px);
    }
}

/* camera.c, game thread, before it shows a frozen frame: a clean photo of it. */
void touch_take_photo(int flash) {
    pthread_mutex_lock(&T.mx);
    T.shot |= 1;
    T.shot_flash = flash;
    pthread_mutex_unlock(&T.mx);
}
#endif
