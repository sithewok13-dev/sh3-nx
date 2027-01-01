# Silent Hill 3 for iOS: QA checklist

## iOS layer

Tested on the Linux rig (mesa, SDL dummy audio) and by reading the code. Nothing here was run on a phone or the
iOS simulator: the only self-hosted Mac runner in jk-files is PSO's, so there was none for this.

| Item | How | Result | Fix |
|---|---|---|---|
| Touch controls and tray (tests/run-touch-test.sh) | Linux | pass | |
| Touch sounds and iOS's one sound output: a CHEAT or CAMERA sound played before the game's DirectSound is up (the launcher, or its first moments) opened a device of its own and kept it, so DirectSound got "Audio device already open" and the whole game was silent. Now the overlay's device is closed before DirectSound or the launcher opens theirs, and as soon as the game's mixer takes the sounds | Linux, SDL's dummy driver (it refuses a second output as iOS does); new tests/run-touch-sound-test.sh, fails on the old code, passes with ASan/UBSan | fixed | 347641c |
| A movie's soundtrack wrote over the overlay's sounds in the mix (`=` instead of `+=`) | static | fixed | 347641c |
| Touch sounds while the launcher holds the output | static | silent there (the launcher's own menu sounds play); not fixed | |
| Saves: Documents/savedata (the Files app's folder); every WriteFile is flushed, so an app kill keeps them | static | ok | |
| Background / foreground: the game thread parks at its next Present (2 s wait) | static | ok. If the game draws no frame for 2 s (a long load) it keeps drawing in the background; ANGLE/Metal then refuses its GPU work rather than crash, by Apple's rules. Not reached on a phone | |
| Audio after app switching / a phone call | not reached (SDL's CoreAudio handles the audio session) | phone check | |
| ANGLE/Metal context loss | static | no handling: eglSwapBuffers' result is not checked. Metal contexts aren't lost on app switching, so no fix made | |
| Frame pace 30 / 60 / 120 | static | 30 and 60 (tray RATE, swap interval 1). 120 is not possible: Info.plist has no CADisableMinimumFrameDurationOnPhone and the game runs at 60 at most | |
| Resolution scaling | static | the game's picture is scaled into the window keeping its aspect (d3d8.c present_blit) | |
| Rotation and safe areas | static | landscape left and right only; the buttons keep a fixed 48 pt inset on wide phones (20 pt on others), not the phone's real safe area | |
