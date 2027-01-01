# Upscaling

Upscaling lets the graphics card draw the 3D picture smaller than the window and fills in the rest, so the game runs faster or looks cleaner. Set it
in the game's settings menu (F1, or **-** and **+** held together for a second): **Resolution** below the window's (720p for a 1440p window, 1080p for 4K), then **Upscaling**; a new choice starts with the next start of the game. All of it needs the
Vulkan renderer: with **Renderer** on *Automatic* the game changes to it when you choose Temporal or one further down (on NVIDIA cards it otherwise
uses OpenGL); with *OpenGL* they do nothing.

| Setting | What it does | Graphics card | Extra file |
|---|---|---|---|
| Off | no upscaling | any | no |
| AMD FSR 1 | enlarges each picture, sharper edges | any | no |
| Temporal | this project's own; gathers detail from several pictures | any | no |
| AMD FSR 2 | the same idea, AMD's, better on thin lines and movement | any | no |
| AMD FSR 3 | AMD's newer version of it (3.1, the upscaler only) | any | no |
| AMD FSR 4 | AMD's machine-learning upscaler | Radeon RX 9000 or 7000, **Windows only** | yes, AMD's |
| NVIDIA DLSS | NVIDIA's machine-learning upscaler | GeForce RTX, Windows or Linux | yes, NVIDIA's |

FSR 2, 3, 4 and DLSS also work with Resolution at the window's own size: they then only smooth edges (what NVIDIA calls DLAA). When one cannot start, the game uses
Temporal in its place, goes on, and writes the reason to its log (`nvn_vk_temporal: ...`). The settings menu shows "(not available)" beside it.

**Frame generation** is a separate setting and is this project's own; it works with every upscaler. AMD's and NVIDIA's frame generation are not in the game.

## Adding FSR 4 (Windows)

1. Download `amd_fidelityfx_upscaler_vk.dll` from AMD:
   <https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/v2.4.0/Kits/FidelityFX/signedbin> (open the file, then the download button).
2. Put it beside `tomodachi_native.exe` in the game's own folder where you installed it: `build\work` for Tomodachi Life, `build-<game>\work` for
   the others (`build-miitopia`, `build-sm3dw`). Every game needs its own copy.
3. Start the game and choose **AMD FSR 4**. It needs a current Radeon driver.

If Windows says that MSVCP140.dll or VCRUNTIME140.dll is missing, install Microsoft's Visual C++ Redistributable (x64).

## Adding DLSS

1. Download NVIDIA's file from <https://github.com/NVIDIA/DLSS>, folder `lib`:
   - Windows: `Windows_x86_64/rel/nvngx_dlss.dll`
   - Linux: `Linux_x86_64/rel/libnvidia-ngx-dlss.so.<version>`
2. Put it beside the game program (`build\work` on Windows, `build-linux/work` on Linux; `build-miitopia`, `build-linux-sm3dw` and so on for the other
   games). Keep its name.
3. Start the game and choose **NVIDIA DLSS**. It needs an RTX card and NVIDIA's own driver.

## Why these two files are not included

AMD's FSR 4 and NVIDIA's DLSS are closed programs. This project is under the GPL, which does not allow shipping NVIDIA's with it, and nothing of
NVIDIA's is in the source either: `runtime/up_dlss.c` talks to the driver through declarations written for this project. FSR 2 and 3 are AMD's open
source (MIT licence) and are built in: `third_party/fidelityfx`.

## What has been tested

| | Linux, Radeon RX 9070 XT | Windows program under Wine, same card | Real Windows | GeForce |
|---|---|---|---|---|
| Temporal, FSR 2 | yes | no | no | no |
| FSR 3 | yes | yes | no | no |
| FSR 4 (4.1.2) | not possible | yes | no | not possible |
| DLSS | no | no | no | **no: written from NVIDIA's documentation, never run** |

By game, on Linux with the Radeon RX 9070 XT, the world drawn at half the width and height:

| | FSR 1 | Temporal | FSR 2 | FSR 3 | Frame generation |
|---|---|---|---|---|---|
| Tomodachi Life | yes | yes | yes | yes | yes |
| Miitopia | yes | yes | yes | yes | yes |
| Super Mario 3D World + Bowser's Fury | yes | yes | yes | yes | yes |
| Super Mario RPG | yes | yes | yes | yes | yes |

Things that move by themselves (characters) are found by their distance: where it is not what the camera's own movement explains, the older pictures are
not used, so nothing shows through a walking figure. Its outline is less smooth than the scenery's while it moves.

Temporal, FSR 2, 3, 4 and DLSS need to know where the camera is, which every game keeps somewhere else. In a game whose camera is not known yet they
do nothing and the picture is drawn in the full size; FSR 1, sharpening and frame generation work in every game.

Without an RTX card DLSS is refused and Temporal takes over (tried on both systems).

Reports are welcome: say which graphics card, driver and setting, and attach the log.
