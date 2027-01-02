<p align="center"><img src="assets/builder/128.png" width="128" alt="KoharuRecompiler"></p>
<h1 align="center">KoharuRecompiler</h1>
<p align="center">A Nintendo Switch game recompiler: your own games, rebuilt as native PC programs for Linux and Windows.</p>

KoharuRecompiler takes the Nintendo Switch game file **you** provide, translates the game's code to C and compiles it for your PC. The result
is a normal program, with no emulator underneath. It adds upscaling, frame generation, mouse and keyboard play, and mods.

It builds the four games [listed below](#games), not every Switch game: each one needs some work of its own first.

> [!IMPORTANT]
> **No game files are included, and there is no help here with getting any.** You need your own copy of each game and the keys dumped from
> your own Switch. This project is not made by, affiliated with or endorsed by Nintendo.

> [!WARNING]
> **Early beta: so far this version has only been tested on one PC, running CachyOS (Linux).** See [what has been tested](#what-has-been-tested).
> The Windows build has never run on real Windows. Reports of what works and what does not are very welcome.

![The builder's list of games](docs/images/installer.png)

## Games

| Game | Version | State |
|---|---|---|
| **Tomodachi Life: Living the Dream** | 1.0.4, or 1.0.0 without the update | Playable |
| **Miitopia** | 1.0.3 | Plays from the start, with a Mii maker made for this project, to the first world map, at its own 30 frames a second (frame generation makes it smoother). The Mii maker needs the Mii parts of your console: setup takes them from a cartridge image (`.xci`) of any game or from a dump of your console's firmware, when it finds one |
| **Super Mario 3D World + Bowser's Fury** | 1.2.2 | Plays: title, world map, the first level and saving in 3D World, and the start of Bowser's Fury, at 60 frames a second |
| **Super Mario RPG** | 1.0.1 | Plays: title, opening film, the first rooms of Bowser's Keep, the menus, battles and saving, at 60 frames a second, with sound |

**The three newer games were only tried with scripted key presses, as far as the table says. Nobody has played them through**, so expect problems later on.

More can be added: [docs/NEW_GAME.md](docs/NEW_GAME.md).

## What has been tested

Everything was tried on the same PC: CachyOS (KDE Plasma, Wayland), AMD Ryzen 5 9600X, Radeon RX 9070 XT with Mesa's RADV driver.

| | Status |
|---|---|
| **CachyOS** | Works in all four games: building, playing as far as said above, FSR 1, 2 and 3, frame generation. Sound and saving were checked in all but Miitopia, mods in Tomodachi Life only |
| **Other Linux distributions, Steam Deck** | Not tested with this version. The installer knows pacman, apt and dnf |
| **Windows 10 / 11** | **Not tested.** This version's Windows programs were built but not started. An earlier beta ran Tomodachi Life under Wine on the CachyOS PC. The builder has never run on Windows |
| **NVIDIA and Intel graphics cards** | Not tested with this version |
| **FSR 4** | Worked in an earlier beta's Windows program under Wine, with Tomodachi Life, on the card above |
| **DLSS** | **Never run**: there was no NVIDIA card to try it on |
| **Android** | Not tested with this version; the code is the original project's |

The [original project](#credits-and-licence) was tested by its author and players on more systems, but that says nothing certain about the changes made here.

## Features

- **A simple builder:** choose the game, choose your files, build, play.
- **Menu entries and shortcuts** for every game; the builder repairs them when you move its folder.
- **Updates** from inside the builder; only what changed is built again.
- **Resolution** from 540p to 4K and above; 1440p by default. Widescreen up to 21:9.
- **Upscaling:** AMD FSR 1, 2 and 3, and a temporal upscaler of this project's own. AMD FSR 4 and NVIDIA DLSS work with one extra file that you
  add yourself: [docs/UPSCALERS.md](docs/UPSCALERS.md).
- **Frame generation** for monitors faster than 60 Hz, and sharpening.
- **Keyboard or controller**, with on-screen prompts that show your keys or your buttons and change by themselves when you switch. Mouse control in
  Tomodachi Life and in Miitopia's Mii maker.
- **Mods:** a page to add, sort and switch them; mods made for emulators or a modded Switch work, and so do code plugins and shared Miis (`.ltd`).
- **Fast-forward.** In Tomodachi Life also faster menus, saving at any moment, save backup and import.

## What you need

- **A 64-bit PC** with 10 to 20 GB free for each game, and 8 GB of RAM or more (16 GB recommended).
- **Linux:** a graphics card with a Vulkan 1.3 driver. **Windows:** Windows 10 or 11, and a card with Vulkan 1.3 or OpenGL 4.5.
- **Your games**, dumped from your own Switch: the base game (`.xci`, `.nsp` or `.nsz`) and its update (`.nsp` or `.nsz`). Other updates than these are
  not supported:

  | Game | Base game's title ID | Update |
  |---|---|---|
  | Tomodachi Life: Living the Dream | `010051F0207B2000` | 1.0.4, `010051F0207B2800` (optional: without it you get 1.0.0) |
  | Miitopia | `01003DA010E8A000` | 1.0.3, `01003DA010E8A800` (needed) |
  | Super Mario 3D World + Bowser's Fury | `010028600EBDA000` | 1.2.2, `010028600EBDA800` (needed) |
  | Super Mario RPG | `0100BC0018138000` | 1.0.1, `0100BC0018138800` (needed) |

- **Your console's `prod.keys`.** They are used on your PC only, and never shown or sent anywhere.

A folder you already unpacked, with `exefs` and `romfs` inside, works too and needs no keys.

## Install on Linux

```bash
git clone https://github.com/ShimoeKoharu/KoharuRecompiler.git
cd KoharuRecompiler
./KoharuRecompiler.sh
```

Choose a game and your files, press **Build the game**, then **Play**. Each game also gets an entry in your application menu and on your desktop, unless you
untick that. Missing system packages are installed first, and your desktop asks for your password
once for that. Compiling Tomodachi Life took about 15 minutes on the PC above; an older one can need an hour or two. You can stop and go on later.

More, with Steam Deck, updates and troubleshooting: [docs/LINUX.md](docs/LINUX.md).

## Install on Windows (untested)

1. Install **Python 3.10 or newer** from [python.org](https://www.python.org/downloads/).
2. Download **`KoharuRecompiler-Windows-<version>.zip`** from this page's [Releases](https://github.com/ShimoeKoharu/KoharuRecompiler/releases) and
   unpack it into a folder of its own. GitHub's "Source code" files are not enough: the Windows programs are only in that zip.
3. Open **`KoharuRecompiler.cmd`**. Windows may warn that the program is unknown, because it is not signed.
4. Choose a game and your files, and press **Build the game**. This can take an hour or more.
5. Press **Play**, or use the game's shortcut on the desktop or in the Start menu.

The installer downloads only the tools it needs, such as the LLVM compiler, libopus and FFmpeg, each checked against a fixed SHA-256. Some of them come
from the original project's download page.

Leave Windows' page file on (automatic is best): a game reserves about 13 GB, though it uses far less. Without that room it can crash with
error `0x00000004`. To update, open **Updates** in the builder.

## Settings

**PC Settings** opens in every game with **F1**, a controller's **HOME** / Guide button, or **-** and **+** held together for a second. It has three
pages: **PC Settings** (screen, resolution, upscaling, sharpening, frame generation, widescreen, vsync, renderer, volume, language, and for Tomodachi Life
frame rate, mouse and saving), **Controls** and **Screenshots**. Change pages with **Q** / **E** or L / R, or click. A star marks what changes at the next start.

The settings on the first page are shared: change them in one game and the others start with them too. Keys belong to each game.

- **Upscaling** is for a resolution below the window's. FSR 1 enlarges each picture. Temporal, FSR 2, FSR 3, FSR 4 and DLSS build a sharper one from
  several pictures and keep menus and text at full size; they need Vulkan.
- **Frame generation** (off by default) adds made pictures between the game's 60 a second. Movement looks smoother, the picture comes about 17 ms
  later, and small text that moves fast can show specks. Vulkan only.
- **Fast-forward:** hold **Tab**, or both stick buttons of a controller.
- **Save now** (Tomodachi Life) saves at once and the game goes on.
- **Screenshots:** **F10**, or a controller's Capture / Share button, saves a PNG of the game without the menu. The **Screenshots** page shows them, large or
  side by side, deletes them and opens their folder. **Controls** has the key ("Take a screenshot").

Everything of yours is in one `koharu` folder, with a folder for each game. `<Game>` is `Tomodachi Life`, `Miitopia`, `Super Mario 3D World` or
`Super Mario RPG`; `<id>` is `miitopia`, `sm3dw` or `smrpg`:

| | Linux | Windows |
|---|---|---|
| Shared settings | `~/.local/share/koharu/graphics.ini` | `%APPDATA%\koharu\graphics.ini` |
| Saves | `~/.local/share/koharu/<Game>/userdata` | `%APPDATA%\koharu\<Game>\userdata` |
| Screenshots | `~/.local/share/koharu/<Game>/screenshots` | `%APPDATA%\koharu\<Game>\screenshots` |
| Keys | `~/.local/share/koharu/<Game>/controllers.ini` | `%APPDATA%\koharu\<Game>\controllers.ini` |
| Build, Tomodachi Life | `build-linux` | `build` |
| Build, the other games | `build-linux-<id>` | `build-<id>` |

Saves and settings of an earlier version move there by themselves at the next start.

**Tomodachi Life 1.0.4 upgrades a 1.0.0 save, and 1.0.0 cannot read it afterwards**, so back it up first if you may go back.

The first start, and the first one after some updates, prepares the game's shaders behind a progress bar (about 30 seconds in 3D World on the PC above). The
same happens after a graphics driver update, or a change of resolution or widescreen. A place you visit for the
first time can still stutter for a moment.

## Controls

The games are played as on a docked Switch. The words in brackets say what a button does in Tomodachi Life. The other three games have
keys of their own, listed below.

| Switch | Controller | Keyboard |
|---|---|---|
| A (confirm) | A; PlayStation: cross (the game then shows the PlayStation symbols) | Enter or Space |
| B (back) | B; PlayStation: circle | Esc, Backspace or B |
| X (menu) / Y (residents) | X / Y; PlayStation: square / triangle | X or M / Y or R |
| L / R, ZL / ZR | shoulders, triggers | Q / E, Z / C |
| + / - | Start / Back | = / - (or the number pad's + / -) |
| Left stick (the hand) | left stick | W A S D or the arrow keys |
| Right stick (camera) | right stick | J / I / L / K |
| D-pad | D-pad | number pad 4 / 8 / 6 / 2 |
| Stick pressed in, left / right | stick buttons | G / F |

**Super Mario 3D World** uses these instead (the rest is as above):

| Action | Switch | Keyboard and mouse |
|---|---|---|
| Jump, and back in menus | B | Space (or Backspace, B) |
| OK in menus (also jumps) | A | Enter |
| Dash, attack, pick up | Y / X | left click (or Y, R) / X, M |
| Crouch | ZL / ZR | Ctrl (or Z) / right click (or C) |
| Pause | + | Esc (or =, number pad +) |

**Super Mario RPG:**

| Action | Switch | Keyboard and mouse |
|---|---|---|
| Jump, and back in menus | B | Space (or Backspace), right click |
| OK, talk, attack | A | Enter, left click |
| Menu | + | Esc (or =, number pad +); in a menu Esc goes back |
| Items / special moves | X / Y | X or T / Y or R |

**Miitopia:** OK is Enter, Space or left click, back is Esc, Backspace or right click, and the menu is X or M.

With the keyboard in use, every game's prompts show your keys in place of the Switch buttons; with a controller they show its buttons.

**In Tomodachi Life** keys move the hand like a stick: a tap nudges it (half speed for the first 0.3 s, for small targets), a held key crosses
the screen, and diagonals are no faster than straight moves.

**Mouse in Tomodachi Life** (off by default; PC Settings, **Mouse controls**): the hand follows the mouse. Left click = A, right click = B. On
the island, drag with the left button to move around (the ground stays under the cursor), click a place to bring it to the
middle (the game names what is there), click the hand or that name to go in, hold the button on a Mii to grab them (then
point where to carry them and click to put them down), turn the view by dragging with the middle
button, and zoom with the wheel. In menus and dialogs (the X menu, Settings, questions) pointing at a button selects it,
a click presses it (a click beside the buttons does nothing) and the wheel moves the selection. Tabs and arrows can be
clicked, sliders follow the mouse while the button is held, and dragging beside the buttons turns the Mii in the editor. Anywhere, a click on a
button prompt shown on screen ("+ Buy", "L More info", the island's menu and residents icons, the B back arrow) presses
that button. On the Palette House canvas the pen is where the mouse is and draws while the left button is held.
On the keyboard for names
and words, pointing selects a key, a left click types it and a right click deletes; the hints at its top can be clicked too.

**Mouse in Miitopia, 3D World and Mario RPG** (always on): in menus the mouse works like a finger on a touch screen. Pointing at a button
selects it, a click presses it, and the button hints on screen can be clicked. In Miitopia you can also click a place on the
map to walk there, and drag a dish onto a Mii at the inn. While playing 3D World and Mario RPG the mouse buttons are the keys set under **Controls**.

**Changing the keys**, in every game: PC Settings (F1), **Controls**. Choose a button and press the new key or mouse button; Delete leaves
it without one, and "Back to the default" at the end of the list restores them all. A key another button had moves to the new one. Tab, F1, F2, F11, F12 and the screenshot key are
taken. For a controller, pick it in the first row with left / right; what you change holds for every controller of that kind. The same is in the game's `controllers.ini`, where a button can have
up to three keys (`A = ENTER, SPACE`; the mouse buttons are `MOUSE1` to `MOUSE5`). A keyboard section still holding the old default keys (Z / X / C / V) is moved to the
keys above by itself; one you changed is kept.

## Mods

**KoharuRecompiler** has a **Mods** page: add a mod from a folder or a zip, switch it on or off, change the order, remove it. It
says what each mod is, warns when two change the same file, and refuses what is not a mod for this game. For Tomodachi Life, shared Miis
and creations (ShareMii's `.ltd` files) are put into your island's save with **Add to island**; close the game first, and have
an island that was saved at least once.

By hand: put each mod in its own folder in `mods` inside the game's build folder (for Tomodachi Life `build\mods`, or `build-linux/mods` on Linux; made at
the first start). Mods made for emulators or a modded Switch
(LayeredFS) work as they are: the game uses the first `romfs` folder inside each mod, for example
`build\mods\MyMod\romfs\...` or `build\mods\MyMod\atmosphere\contents\010051F0207B2000\romfs\...`. When two mods change the
same file, the one higher in the list wins (without a list, `mods.txt`, the one whose folder name comes first). `exefs` code patches cannot
work here (the game's code is translated ahead of time), but a mod can bring a plugin that replaces any of the game's
functions: see [docs/MODDING.md](docs/MODDING.md).

## Local Play (Tomodachi Life's Mii exchange)

Tomodachi Life shares Miis through Local Play. Here Local Play runs over the network: in the Windows launcher's SETTINGS, **LOCAL PLAY
ONLINE** = *Same network* for PCs at home, or *Host* (your game shows a room code in its title and copies it) and *Join*
(paste your friend's code) over the internet. It is off by default.

## Known issues

Found in this version:

- FSR 4 and DLSS fall back to the temporal upscaler when they cannot start; the log says why.
- Frame generation can show specks on small, fast-moving text.
- With FSR 2 and FSR 3 the outline of a moving character is a little rougher than the scenery.

Carried over from the original project (Tomodachi Life), and not checked again here:

- Very large islands (30 or more residents) run slowly on some PCs.
- On some PCs the soft shadows under Miis and glowing things flicker in a three-frame cycle.
- Face paints made before the original's version 1.0.2 open in the editor with an empty or older canvas; pressing Done there replaces the face.
- Now and then a Mii's line shows without its voice.
- Local Play over the internet has not been tried between two real home routers.

## Reporting a problem

Open an [issue](https://github.com/ShimoeKoharu/KoharuRecompiler/issues) with the game and its version, your system, graphics card and driver, what you did
and what happened. Attach the log:

- **Linux:** `last_run.log`, in the folder above `userdata` (see [Settings](#settings)), and `logs` in the build folder when the build failed.
- **Windows:** the newest file in `logs` in the build folder, and `tomodachi_play_crash.txt` from there if the game closed by itself.

Logs can hold folder names of your PC, so look through them first. **Never attach game files or keys.** If something flickers, press **F12** while it happens:
the game saves the next 8 pictures in `work/flicker` of the build folder. Those are pictures of the game; send them only if asked.

## More

| | |
|---|---|
| [docs/LINUX.md](docs/LINUX.md) | Linux and Steam Deck |
| [docs/UPSCALERS.md](docs/UPSCALERS.md) | every upscaler, and how to add FSR 4 and DLSS |
| [docs/MODDING.md](docs/MODDING.md) | making mods and plugins |
| [docs/ANDROID.md](docs/ANDROID.md) | Android handhelds (the original project's guide) |
| [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | how it works, and building by hand |

## Credits and licence

**KoharuRecompiler is a changed version of [TomodachiLife-recomp](https://github.com/josiahg2502-glitch/TomodachiLife-recomp)** by josiahg2502-glitch and
its contributors, starting from its version 1.0.3. The recompiler and nearly all of the runtime are their work, which is itself built on
[ssbu-recomp](https://github.com/Denkishi/ssbu-recomp). Please do not report problems of this version to them.

Changed here since December 2026: Miitopia, Super Mario 3D World and Super Mario RPG, the builder window with its updates, the mods page, the temporal upscaler, FSR 1 to 4, DLSS, frame generation, keyboard prompts,
mouse control in every menu, graphics fixes, and a Windows build made on Linux. Much of it was written with the help of Claude, an AI model.

**Licence: [GPL-3.0](LICENSE)**, as the original. You may use, change and share it under the same terms.

Third-party code: SDL 3 (zlib), Dear ImGui (MIT), AMD FidelityFX Super Resolution 1, 2 and 3 (MIT, `third_party/fidelityfx`), glslang (BSD and others),
stb (MIT / public domain), libopus (BSD), FFmpeg (LGPL, downloaded by the installer) and the open-source fonts in `runtime/fonts_open` (see the README
there). The launcher's Mii import (`launcher/mii_ltd.h`) is a port of [ShareMii](https://github.com/Star-F0rce/ShareMii) by Star-F0rce (GPL-3.0). What is known
of the formats of shared Miis and creations comes from ShareMii, LTDLauncher and TL-UGC-Editor.

*Tomodachi Life*, *Miitopia*, *Super Mario* and *Nintendo Switch* are trademarks of Nintendo. AMD, FSR, NVIDIA and DLSS are trademarks of their owners.
