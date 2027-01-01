# Adding a game

The builder can build more than one Switch game. Everything that belongs to one game is in [`scripts/games.py`](../scripts/games.py); the lifter, the
renderer, sound, input and saves are shared. A new game usually builds soon; running needs the system functions it uses and Tomodachi Life does not.

Never commit anything of the game: no code, pictures, names out of its files, or keys.

## 1. Describe it

Add a `Game(...)` line to `GAMES`: its id (also the name of its build folder, `build-linux-<id>`), names, title ID, the code size of `main` in each
version, the code sizes of its `sdk`, and the folders in its RomFS. `setup.py` prints the sizes of a dump it does not know. Start with the status
`EARLY`; the note is the sentence the builder shows, so say what really works.

## 2. Build it

```bash
deps/venv/bin/python scripts/setup.py --target linux --game <id> --dump <folder with exefs and romfs>
```

## 3. See which functions are missing

```bash
deps/venv/bin/python scripts/run.py --game <id> --seconds 20 --userdata <test folder> --env SSBU_AUDIT_DUMP=audit.txt
awk -F'\t' '$1=="import" && $4=="0" && $7=="0"{print $2}' build-linux-<id>/work/audit.txt
```

The first command writes every function the game imports and ends. The second prints those without an answer. For each one:

- **Plain code of the SDK** (sums, strings, containers, Mii data): add its name to [`tools/lifter/sdklift_roots.txt`](../tools/lifter/sdklift_roots.txt), in the
  block for the other games. It is then lifted from the player's own `sdk` file.
- **A call to the console's system** (accounts, network, applets): write a small handler in [`runtime/nnmore.c`](../runtime/nnmore.c). It only fills gaps, so
  Tomodachi Life stays as it is.

## 4. Find out why it stops

These go after `--env` (one each), and work with every game:

| Setting | What it gives |
|---|---|
| `SSBU_TRACE=<file>` | the first three calls of every function, in `work/` |
| `SSBU_IMPORT_COUNTS=1` | how often each function was called: a game that waits for something asks for it again and again |
| `SSBU_FSLOG=1` | every file it opens |
| `SSBU_SEQ="60:Z 90:Z"` | presses A by itself |
| `SSBU_SHOT_EVERY=100` | a picture every 100 frames (`SSBU_SHOT_FROM`, `SSBU_SHOT_TO`, `SSBU_SHOT_DIR`) |
| `SSBU_FRAMEDRAWS=<frame>` | the number of draws in 60 frames from there |
| `SSBU_CRASH_MEM=1`, `SSBU_CRASH_PEEK="x1:0:8"` | at a crash: the memory every register points to, or what is found along a chain of pointers from one |
| `SSBU_MIIMAKER="  >>v*!"` | uses the Mii maker by itself (`runtime/miimaker.c`, `test_keys`) |
| `SSBU_VK_UILOG=<frame>` | every pass, draw and copy of that frame, with its textures; small 3D colour tables are written out after each pass into them |
| `SSBU_POOLLOG=<texture id>` | (hexadecimal) who registers, replaces and ends that entry of the texture pool |

## 5. Upscaling

FSR 1, sharpening and frame generation work on the finished picture, in any game. Temporal, FSR 2, 3, 4 and DLSS need the camera:

1. `TOMO_DRAWLOG=<frame>` prints one frame's passes: targets, distance images, the textures the full-screen passes read, copies, and where a projection
   matrix is in the vertex stage's parameter buffers.
2. Find the buffer with the view and the view-projection matrix, and add its size and the two offsets to `k_cam` in
   [`runtime/nvn_vk_temporal.c`](../runtime/nvn_vk_temporal.c). The matrices are checked at every use: a buffer that only has the same size is left alone.
3. The world ends at the first pass without a distance image that reads the world's picture, or at a copy of it. That fits both games added so far.
4. Try it: `SSBU_VK_TEMPORAL=1` (2 the same, 3 FSR 2, 4 FSR 3) with `SSBU_VK_SCALE=0.5`. At the end the log says how many pictures were made from several frames.

## How far the others are

| Game | State |
|---|---|
| Miitopia | 30 frames a second, as on the console (it moves by a fixed step per frame), from the start through the Mii maker and the intro to the first world map. The console's Mii editor is replaced by our own (`runtime/miimaker.c`, heads drawn by `runtime/miirender.c`), which needs the Mii parts of the system (title `0100000000000802`); `scripts/system_parts.py` takes them from your own files. |
| Super Mario 3D World + Bowser's Fury | 60 frames a second: title, world map, level 1-1 (running, jumping, losing a life) and saving; the start of Bowser's Fury. What it needed: a thread's stack in its `ThreadType` (`runtime/os_threads.c`; without it loading a level stopped), a race of the game's own between its background jobs closed (`runtime/gamefix.c`: some starts stayed black), textures used through a byte copy of their object kept (`tex_retire`), and the slices of a 3D texture drawn as separate targets. Open: in about one of twenty runs a stretched shape (in level 1-1 a hill, or a piece of wall) lies across the picture for two to three seconds, then goes by itself. In a bad frame every draw's command, mesh, indices, matrices and state are the same as in a good run, and the bytes bound on the graphics card are the game's, byte for byte; no shader is compiled meanwhile. So it is not vertices past the end of a buffer, a mesh rewritten after the submission, a stale copy or a shader cache. |
| Super Mario RPG | 60 frames a second: title, opening film, autosave, the first rooms of Bowser's Keep, menus and battles. The first Unity game here (IL2CPP, SDK 14); what that needed is below. Left out because nothing has asked for them: multisampled separate textures, and `nvnCommandBufferSetViewportSwizzles`. |

## What a Unity game needs that Nintendo's own engines did not

All of it is in the shared code now, so the next Unity game starts further on:

- **Textures and samplers apart.** The shaders join them themselves: textures from constant buffer 2 + 0x168, samplers from + 0x568, images from + 0x120
  (`sep_unit` in `runtime/mx_translate.c`, `sep_apply` in `runtime/nvn_vk_draw.c`).
- **Exceptions.** C# exceptions are C++ throws through lifted code, and there is `setjmp` too (`tools/lifter/recomp_eh.py`, `runtime/nnunwind.c`).
- **Memory.** The garbage collector asks the system which memory is there and stops the other threads to read their registers and stacks
  (`runtime/os_threads.c`, `runtime/nnmore.c`).
- **Files.** A RAM disk and temporary storage: folders of the run, removed at its end (`runtime/nnfs.c`).
- **Sound and film.** Opus packets for six channels and several streams at once (`runtime/nnaudio.c`), VP9 films written straight into the game's
  textures (`runtime/nnmovie_mf.c`).
- **Quads** are turned into triangles (`prim_conv`), and some vector instructions no other game had (`runtime/neon.h`).
- **A value's slope.** Newer shaders take it with `SHFL` and a mask that keeps them inside one 2x2 block of pixels. Read without the mask the shadows
  under the characters fall apart into blocks.
- **The camera** for the temporal upscalers is a buffer that holds the view-projection alone, by columns, with the distance from 1 (near) to 0
  (`tu_camera_unity` in `runtime/nvn_vk_temporal.c`).
- **Button icons** come in three forms: a row of them in one picture, a picture each, and letters in the text (`runtime/keyunity.c`). `TOMO_TEXDUMP=<folder>`
  writes every texture as a picture, which is how to find them.

Delete `cache/vk` in the game's build folder, or raise `MX_VK_VERSION`, after a change of the shader translator: the cache is found by the game's code only. The next start then throws away what the old version left and makes the shaders anew (a long first start; the modules are kept packed, `runtime/spz.h`).
