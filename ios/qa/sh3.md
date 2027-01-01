# Silent Hill 3 for iOS: QA checklist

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
