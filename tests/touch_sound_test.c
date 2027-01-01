/* The overlay's sounds (src/runtime/touch_sound.c) and iOS's one sound output. SDL's dummy audio driver, like
 * its iOS one, refuses a second output device ("Audio device already open"), so this runs where the phone would
 * fail: a CHEAT or CAMERA sound played before the game's DirectSound is up (the launcher, the first moments)
 * must not keep the output, or the whole game is silent; once the game's mixer is up the sounds go into it.
 * tests/run-touch-sound-test.sh */
#include "../src/runtime/rt.h"
#include <SDL2/SDL.h>
#include <stdarg.h>

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
static int mixer_up, mixed;
int dsound_overlay(const float *s, int n) { (void)s; if (!mixer_up) return 0; mixed += n > 0; return 1; }

static int failures;
static void check(const char *what, int ok) {
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}
static SDL_AudioDeviceID game_opens(void) {  /* what DirectSoundCreate8 does */
    SDL_AudioSpec want = {.freq = 44100, .format = AUDIO_F32SYS, .channels = 2, .samples = 1024};
    touch_sound_release();
    return SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
}

int main(void) {
    if (SDL_Init(SDL_INIT_AUDIO)) { printf("no SDL audio: %s\nFAIL\n", SDL_GetError()); return 1; }
    SDL_AudioSpec want = {.freq = 48000, .format = AUDIO_F32SYS, .channels = 1, .samples = 1024};
    SDL_AudioDeviceID a = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0), b = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    check("this driver has one output, as iOS does (a second open is refused)", a && !b);
    SDL_CloseAudioDevice(a);

    touch_sound_cheat(1);  /* CHEAT in the launcher: the game's sound isn't up yet */
    SDL_AudioDeviceID g = game_opens();
    check("the game's DirectSound gets the output after a touch sound played first", g != 0);
    if (!g) printf("       (%s)\n", SDL_GetError());
    mixer_up = 1;
    touch_sound_shutter();
    touch_sound_cheat(0);
    check("then the shutter and CHEAT's sounds go into the game's mix", mixed == 2);
    if (g) SDL_CloseAudioDevice(g);

    mixer_up = 0;  /* the launcher's sounds: it opens after a touch sound too */
    touch_sound_shutter();
    touch_sound_release();
    a = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    check("the launcher's menu sounds get the output after a touch sound", a != 0);
    touch_sound_release();  /* releasing with nothing open is harmless */
    check("a second release changes nothing", SDL_GetAudioDeviceStatus(a) == SDL_AUDIO_PAUSED);
    SDL_CloseAudioDevice(a);
    SDL_Quit();
    puts(failures ? "FAIL" : "PASS");
    return failures != 0;
}
