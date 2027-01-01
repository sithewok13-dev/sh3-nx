# Silent Hill 3 iOS: QA checklist

## Memory

Branch `team/memory`. Rig: the Linux build with OpenGL ES on mesa (llvmpipe) under Xvfb, the owner's game files
(local copy only), `-DSH2_GLES=ON -DSH3_SANITIZE=ON` (ASan, UBSan and LeakSanitizer on the runtime sources),
scripted keys (`SH3_KEYS`) and `SH3_STATS=1`, which now logs every 120 frames: guest heap size and the part still
held, D3D objects, their GL textures, sound buffers and the process's resident memory. Nothing here ran on a phone.

| Item | How | Result | Fix |
| --- | --- | --- | --- |
| Long session (one hour, title, new game, intro cutscene, first area, scripted walking) | Linux, run B (audio on) | 60 minutes under ASan with the sound mixed into a file. After the first 5 minutes every count stayed exactly the same for the rest of the hour: guest heap 203 MB (108 MB held), 147 D3D objects, 42 GL textures, 15 sound buffers. No crash, no ASan or UBSan error. Resident memory 855 to 902 MB, slowly rising: see the plain-build line. | |
| Resident memory without ASan | Linux, plain GLES build, 25 minutes, same script | 399 to 401 MB from the 5th minute to the 25th, same counts as run B. The creep under ASan was ASan's own quarantine of freed blocks. | |
| Guest heap growth (src/runtime/rt_core.c) | Linux, SH3_STATS | Rises 70 MB (title) to 176 MB (intro) to 203 MB in the first area, 108 MB of it held; then flat. The rest is free lists and the 64 MB quarantine. Heap blocks are never given back to the system (by design): what matters is the high-water mark, far under the arena's ceiling even with the 1 GB arena iOS gives without the extended address space entitlement (768 MB of heap). | |
| Guest heap code | static | Double free and foreign pointers stop the game with a message; quarantine keeps freed contents intact as the comment says. No bug found. | |
| VirtualAlloc table (kernel32.c) | static | Past 1024 live blocks it silently never freed one. Still works; now logged once. | `f5021ef` |
| Sound buffers (src/win32/dsound.c) | static, then test under ASan/LSan | Three leaks: each released buffer left its 3 interface objects; releasing the 3D or notify interface last never freed the buffer (after 512 the game stops with "too many sound buffers"); a duplicate whose source went first mixed from freed memory. All fixed; tests/run-dsound-test.sh covers each, mutation-checked. | `6519a90` |
| Sound buffers in play | Linux, SH3_STATS, run B | 11 at the title, 15 in play, the same for the whole hour | |
| D3D objects and GL textures (src/d3d8) | Linux, SH3_STATS; static | 147 objects, 42 textures in the first area, flat. Release frees GL names and guest objects; device Reset balances its references. | |
| Camera freeze recording (d3d8.c) | static | One frame of draws, each with a 5.7 KB state copy (at most 65536 draws), freed when the camera ends. A one-off spike, not a leak. | |
| CAMERA photos on iOS (ios_photos.m) | static only (no iOS SDK here) | Each photo's UIImage, and a full-screen copy of the frame (about 12 MB), stayed for good: it is autoreleased on the game's thread, whose pool is never drained (no ARC). Now in its own pool. | `034825e` |
| Touch overlay (touch.c, touchUiRender_gl.c) | tests/run-touch-test.sh under ASan/LSan; static | No leak of ours (one 1 KB D-Bus item inside SDL). GL objects made once, deleted on context loss; vertex arrays grow to the largest frame and stay. | |
| Emblem pictures (game/emblem.c) | tests/run-emblem-test.sh under LSan | The code frees them (touch.c); the test leaked its own copies. | `d5f1212` |
| Thread signal stacks (src/runtime/host.c) | LSan on the rig, then test | 64 KB per thread never freed. Fixed; tests/run-host-thread-test.sh. A thread's record and wake pipe still stay (the handle may use them); the game kept the same 7 threads (14 pipe descriptors) at every check over the first 16 minutes of run B, so they don't add up. | `d2378e1` |
| LeakSanitizer during play | Linux, leak check at 20, 40, 60 minutes | At 20, 40 and 60 minutes: one 1 KB block inside SDL's D-Bus connection each time (the same one, not ours), nothing else. | |
| Low memory warning (ios.c) | static | Now logs the same counts as SH3_STATS to sh3.log | `f26402a` |
| Area changes, one by one | not reached | The scripted walk stays in the first area; only title to game to first area was measured. | |
| Save and load | not reached | No save on the rig: the Load Game screen says "No save data", and a save needs an in-game save point the script can't walk to. | |
| Cutscenes | Linux | The opening cutscene ran inside the long session; no rise after it. | |
| Rig fixes | Linux | zlib link for the Linux build (`bedf7fa`); SH3_KEYS parsed once, an hour-long script had slowed the game to 2 fps (`48ba9ea`). | |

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

## First half

Heather's story from the opening to the end of Hazel Street Station and Brookhaven Hospital (up to the return to
the apartment). Branch `team/sh3-first`.

Rig: Linux, `-DSH2_GLES=ON` (the phone's renderer, through mesa llvmpipe under Xvfb), built with ASan, UBSan and
LSan, over the owner's game files (kept outside the repos). Scripted keys (`SH3_KEYS`), `SH3_PEEK`, `SH3_SHOT`.
Nothing here was tried on a phone.

| Item | How | Result | Fix |
| --- | --- | --- | --- |
| Linux build links | Linux | Failed: `emblem.c` uses zlib, and the desktop build never linked it | CMakeLists.txt links ZLIB (this branch) |
| Boot, title, New Game | Linux | Works: title, menus, New Game, the opening cutscene | - |
| Opening (Lakeside Amusement Park): first area loads, Heather walks | Linux | Works, draws correctly | - |
| In-engine cutscenes in the opening | Linux | Play (render mode 2), skip with the skip key | - |
| Pause menu (Resume, Save, Load, Inventory, Quit) | Linux | Opens and closes, cursor moves | - |
| Flashlight: given in the opening | Linux | 0x712CA84 bit 2 goes on when she gets it; the light comes on | - |
| Flashlight on/off (the LIGHT key) | Linux | Each press flips 0x712CABC bits 0-1 between 1 (on, strength 1.0) and 0 (off); the light visibly goes off and on | - |
| Flashlight flag for LIGHT's picture (`game_flashlight_on`) | static + Linux + unit test | Was always "off". Now 0 none / 1 off / 2 on, from the two values above (2 turning on counts as on, 3 turning off as off) | controls.c (this branch), tests/run-flashlight-test.sh |
| "light probe" memory scan | static | Removed (it kept two big memory snapshots on each press); LIGHT now logs `light: on/off/none yet` to sh3.log 45 frames after a press | controls.c (this branch) |
| Sanitizers over ~3 minutes of play | Linux | No ASan or LSan reports. UBSan reports only misaligned stores in the generated code (x86 allows them) and one shift of 49 in generated code (x86 masks it): not bugs | - |
| Map in the opening | Linux | Not shown on the M key in the nightmare; not checked whether the game has one there | - |
| Inventory screen | not reached | Opened from the pause menu only by cursor; not confirmed in frames | - |
| Save and load | not reached | Save needs a save point; none reached by scripted keys | - |
| Radio | not reached | - | - |
| Central Square Shopping Center, its Otherworld, the Split Worm boss | not reached | Scripted keys can't play through it, and there is no save to start from | - |
| Subway / Hazel Street Station, sewers, Brookhaven Hospital (and its Otherworld) | not reached | As above | - |
| Puzzles, doors, bosses of the first half | not reached | As above | - |
| Touch overlay's LIGHT picture following the game | not reached on a phone | The rule is unit tested; the picture itself only shows on iOS | - |

## Second half

From the apartment to the church and the final boss, the endings and new-game-plus. Tested on the Linux rig:
the phone's renderer (SH2_GLES, OpenGL ES 3.2 on mesa llvmpipe) with ASan and UBSan, from the owner's game
files (this copy's sh3.exe, SHA-1 d851669e..., which the port accepts). Nothing here was run on a phone.

Late areas were reached with `SH3_WARP` (85e3a37): a New Game whose first stage is swapped for a late one, so
each area loads with a new game's story flags, at the opening's room, and Heather walks around for ~15 s. This
tests loading and drawing each area and running its code; it does not play the area's story.

Stages (byte 0x70E66D9) and their data, from the exe's table at 0x6B7100: 14 am (apartment), 15 cm, 16 ot,
17 cc, 18 th, 19-1C hp (hospital), 1D hc, 1E-20 hu (hospital, other world), 21-23 tp (amusement park; 21 and 22
are also the opening nightmare), 24 cr (church), 25-26 cu (church, other world), 27 cz (final area).

| Item | How | Result | Fix |
|---|---|---|---|
| Linux build (desktop and SH2_GLES) | Linux | did not link: emblem.c uses zlib, only iOS linked it | aa39427 |
| Lifter: `shl`/`shr` count not masked to 5 bits (UBSan: 1 << 32, 1 << 34 during the opening); C leaves it undefined, x86 masks | Linux, UBSan; new test_lifter_shift_count.py (fails on the old code) | fixed; whole lifter suite passes (471; 3 old tests no longer compiled and were fixed) | bdebbc4 |
| Apartment (14) | Linux, warp | loads bgam.arc, draws, Heather walks; no ASan/UBSan error | |
| Stages 15, 16, 17, 18 (cm, ot, cc, th) | Linux, warp | each loads, draws, walks; clean | |
| Hospital (19-1C hp, 1D hc) | Linux, warp | each loads, draws, walks; clean | |
| Hospital other world (1E-20 hu) | Linux, warp | each loads, draws, walks; clean | |
| Lakeside Amusement Park (21-23 tp) | Linux, warp (and the opening's nightmare, a New Game) | each loads, draws, walks; clean | |
| Church (24 cr) | Linux, warp | crash on arrival: sub_004543B0 reads +0xC of a null object pointer (object table 0x898AC0, field +0x2D8), called from 0x474128. Very likely the warp (the story sets that object up on the way in), not proven | not fixed: phone check |
| Church other world (25-26 cu) | Linux, warp | each loads, draws, walks; clean | |
| Final area / final boss (27 cz) | Linux, warp | same crash as 24, same code, another object (0x8987D0). Same likely cause | not fixed: phone check |
| Callback tables: code addresses in .data/.rdata the recompiler missed (the cause of the v0.03/v0.04 crashes) | static, whole exe | 4 candidates, all mid-function bytes: none missing | |
| 307 stubbed call targets: 54 outside any function | static | each sits after an unconditional jump in data decoded as code: never run | |
| Movies: ed_n, ed_b, ed_u (Normal, Possessed and UFO endings), henshin, huxx | static | all named by the exe exist, same spelling (paths are matched ignoring case anyway) | |
| Endings (Normal, Possessed, UFO) | not reached | the movies are decoded by the game's own code; not played | |
| New-game-plus unlocks (data.sys) | not reached | data.sys is read at start (log: save: open ... data.sys) | |
| Cutscenes, doors, puzzles, bosses of the second half | not reached | a warp skips the story; driving them by timed keys was not practical | |
| Save and load in a second-half stage | not reached | no save point found by timed keys; the save code is the same in every stage (first half) | |
