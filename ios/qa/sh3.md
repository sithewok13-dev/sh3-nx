# Silent Hill 3 on iOS: QA checklist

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
