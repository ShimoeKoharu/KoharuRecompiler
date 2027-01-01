# Linux and Steam Deck

The steps below name Tomodachi Life; the other games are built the same way, by choosing them first in the builder (or with `--game miitopia`,
`sm3dw` or `smrpg` in a terminal).

A native Linux build: the game's code is translated to C and compiled on your PC from your own dump, as on Windows, and
it draws with Vulkan. No Wine, no emulator.

**This version has only been tested on CachyOS** (AMD graphics card). Other distributions and the Steam Deck should work, but nobody has tried them with it.

## What you need

- A 64-bit x86 PC or a Steam Deck, 8 GB of RAM or more (16 GB recommended), about 15 GB free.
- A GPU with a Vulkan 1.3 driver (Mesa RADV / ANV, NVIDIA's driver).
- Your game, dumped from your own Switch, either as
  - its package files: the base game (`.xci` or `.nsp`) and, if you have it, the 1.0.4 update (`.nsp`), with your console's
    `prod.keys` in `~/.switch/`; or
  - a folder with `exefs/` and `romfs/` inside (the base game, or the base game with the 1.0.4 update applied). No keys needed.

## Install

Open **`KoharuRecompiler.sh`** in the project folder (double-click it, or run `./KoharuRecompiler.sh`). Choose your game file, the update if you
have it, and your `prod.keys`, then press **Build the game**. When it is done, press **Play**. You can stop and go on later:
finished steps are kept. If system packages are missing, your desktop asks for your password once.

Or in a terminal, which does the same:

```bash
git clone https://github.com/ShimoeKoharu/KoharuRecompiler.git
cd KoharuRecompiler
scripts/linux/install.sh "/path/to/game.xci" "/path/to/update.nsp"
```

With a dump folder instead: `scripts/linux/install.sh "/path/to/your/dump"`. Packages are checked for damage and unpacked into
`build-linux/dump-...` (about 7 GB). Your own files are only read.

`install.sh` does everything, and can be run again after an interruption (finished steps are skipped):

1. **System packages** (asks for your password once): clang, SDL3, FFmpeg, glslang, the Vulkan loader, Python
   (pacman, apt or dnf). Where the distribution has no SDL3 yet (Ubuntu before 25.04, Debian 12), SDL3 3.4.18 is built
   from source into `deps/sdl3-linux`.
2. **The build** (40 minutes to about 2 hours, depending on the CPU and the disk): the game's code is translated and
   compiled, and every shader of the game is prepared for Vulkan, so the first start has much less left to compile.
3. **The game in your application menu** and on your desktop. `scripts/linux/install_desktop.sh --game <id>` makes them again, with `--remove` it takes
   them away. When you moved the project folder, open `KoharuRecompiler.sh` once: it puts them right.

## Play

From the application menu, or `./play.sh`. Saves are in `~/.local/share/tomodachi-recomp/userdata`; the output of the
last start is in `~/.local/share/tomodachi-recomp/last_run.log` (attach it to a bug report).

The controls and settings are the same as on Windows (README.md, "Controls"): any controller SDL knows, keyboard and
mouse; PC Settings in the game's own menu.

## Updates

The builder looks for a new version when it opens: **Updates** gets a pink dot, and its page installs the version and then
offers to build again what changed. `play.sh` also looks, at most once a day, and shows a notice. Without the window:
"Update to the newest release" on the game's application menu entry (right click), or `scripts/linux/update.sh`. Your game
files, saves, mods and settings stay. `KOHARU_NO_UPDATE_CHECK=1` turns the builder's look off.

## Steam Deck

SteamOS is read-only, and its updates remove what is installed into it, so the build runs in a distrobox container
(SteamOS 3.5 and newer include distrobox). `install.sh` makes the container and builds inside it. In Desktop Mode, open
Konsole in this folder (in your home folder) and run this one command, with the real path of your dump in quotes:

```bash
scripts/linux/install.sh "/home/deck/path/to/your/dump"
```

The game starts at 720p on a Steam Deck (PC Settings, **Resolution**, changes it). The application menu entry starts the game
inside the container. To play in Game Mode, add it to Steam as a
non-Steam game (Steam > Add a game > Add a non-Steam game > Tomodachi Life).

## Troubleshooting

- `scripts/setup.py --target linux --status` shows which steps are done; `--redo <step>` repeats one.
- The build's logs are in `build-linux/logs/`.
- `install_deps.sh --no-system` skips the package manager if you install the packages yourself.
- Steam Deck: a menu entry named `tomodachi` that opens an empty terminal is distrobox's own entry for a container made by hand, not
  the game. `distrobox generate-entry tomodachi --delete` removes it. The game's entry, **Tomodachi Life**, appears when the install ends.
- The game says the processor is drawing it, or it runs at a few frames per second and seems to freeze at new scenes: your
  graphics card has no Vulkan 1.3 driver, so Mesa's software one (llvmpipe) took over. `using device` in `last_run.log` names the
  device. Install the card's driver: the package `mesa-vulkan-drivers` or `vulkan-radeon` / `vulkan-intel`, or NVIDIA's own driver.

Of the original project, a player has installed and started the Linux build on a real Steam Deck. This version has been tested on CachyOS only.
Reports are very welcome: attach `last_run.log`, and `tomodachi_native_crash.txt` from `build-linux/work` if the game closed by itself.
