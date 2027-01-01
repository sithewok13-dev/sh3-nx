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
