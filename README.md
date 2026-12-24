<p align="center"><img src="mod/icon.png" width="128" alt="Rock Hard's logo: a guitar pick with a note highway running into a sunset"></p>

<h1 align="center">Rock Hard</h1>

<p align="center"><b>A guitar and bass rhythm game on your phone and your games console in GTA VI.</b><br>For PengVIn on Linux, and for the Windows ports. Single player.</p>

![A song played on the phone in a moving car, at dusk](mod/images/1-sunset.jpg)

Take out your phone, open Rock Hard and play along while someone else drives. It is a real app on the phone's home screen, and it follows the phone as it sways, on foot or in a car.

At home, sit down on the couch and turn on the console: Rock Hard is one of its games, and you play on the big TV.

| The app | The menu | Neon Night |
|---|---|---|
| ![The Rock Hard icon on the phone's home screen](mod/images/2-icon.jpg) | ![Rock Hard's main menu on the phone](mod/images/3-menu.jpg) | ![A song in the Neon Night look](mod/images/4-neon-night.jpg) |

| On the console | On the TV |
|---|---|
| ![Rock Hard among the games in the in-game console's menu](mod/images/5-console-menu.jpg) | ![A song played on the TV in the living room](mod/images/6-console-song.jpg) |

## What it does

- Plays on **your phone** anywhere, and on the **in-game console's TV** at home, with the same songs and scores.
- Plays **Clone Hero and YARG songs**, guitar and bass, with star power, hammer-ons, taps and practice mode.
- **Finds and downloads songs** from inside the game: a main setlist, a Festival tab and Chorus search. Or add your own folder.
- Runs at **your monitor's speed**, not GTA's.
- **Controller, keyboard and mouse.** They go to Rock Hard while it is open and back to GTA when you close it.
- **Guitar controllers:** Xbox guitars and guitars with a modkit are plug and play. PlayStation guitars are untested.
- **Four looks:** Classic, Sunset, Neon Night and Beach Day.
- No account, no server.

## What you need

### On Linux

- GTA VI **1.0.2.1** running in **PengVIn 0.3.1** or newer, on Linux.
- **KDE Plasma on Wayland** works best: Rock Hard follows GTA's window anywhere. On other Wayland desktops GTA has to be fullscreen. GNOME and X11 are untested.
- A 64-bit Intel or AMD PC with glibc 2.38 or newer: current Arch, Fedora, Ubuntu 24.04 or Debian 13. On older systems, build it yourself.
- About 300 MB of space.

### On Windows

- GTA VI **1.0.2.1** running in a Windows port with native mods on. Tested on **VODKA 0.9.2**. larp-more-better should work too, but only its screens were tried.
- GTA in borderless or windowed mode, not exclusive fullscreen.
- About 350 MB of space.

This is the first Windows version. Not tried yet: VISE, HDR, display scaling, several monitors, frame generation together with **show over GTA**, and a PlayStation controller.

## Install

### On Linux

1. **Download** `rock-hard-…-linux-x64.tar.gz` from this repo's **Releases** page.
2. **Unpack it.** You get one folder, `rock-hard`. There is nothing to build or run.
3. **Put that folder in your mods folder.** PengVIn's usual one is `~/.local/share/PengVIn/mods`. The launcher shows yours under **Mods**.
4. **Turn it on.** In the PengVIn Launcher, open **Mods** and switch on **Rock Hard**. Start GTA.

> **Back up your saves before the first run.** The icon is added to the phone's own app list while GTA runs. If GTA ever closes right after that, Rock Hard notices and leaves the icon off.

**To update,** close GTA, delete the old `rock-hard` folder from the mods folder and put the new one there. Your songs, scores and settings are kept elsewhere, in `.pengvin/data/rock-hard/`.

### On Windows

1. **Download** `rock-hard-…-windows-x64.zip` from this repo's **Releases** page and unpack it.
2. **Close GTA.** In the port's launcher, open **Mods**, then its folder.
3. **Copy both** `rock-hard.dll` **and the folder** `rock-hard` into it.
4. **Start GTA** and wait a minute after loading in.

To update, do the same again and replace what is there. Your songs, scores and settings are kept in `%LOCALAPPDATA%\Rock Hard` and `rock-hard.ini`.

> **Back up your saves before the first run** here too. The files aren't signed. If your antivirus blocks one, leave it blocked and tell us.

More is in the `README.txt` of the download. How the Windows version works and is built is in [WINDOWS.md](WINDOWS.md).

### Or build it yourself

This is for Linux. You need Git with LFS, the .NET 10 SDK, Node.js, Python 3 with Pillow, ffmpeg, g++ 11 or newer, curl and unzip. On Arch or CachyOS:

```bash
sudo pacman -S --needed git git-lfs dotnet-sdk-10.0 nodejs npm python-pillow ffmpeg gcc curl unzip
```

Copy this page's HTTPS address, run `git clone` with it, and open a terminal in the new `rock-hard` folder. The first build takes about five minutes and downloads the engine and its art.

```bash
./build-game.sh && ./build.sh
```

The finished folder is `dist/rock-hard`. Go on with step 3 above. To build again later, delete `dist` first.

## Play

**On the phone:** take it out and pick **Rock Hard**, or press **Page Up**.

**On the TV:** turn on the in-game console and choose **Rock Hard**, the third game in its menu, with A or Enter. Page Up works there too. It takes the place of Tenebrae Lux. To play that, or to put Rock Hard in another game's place, change **In the console's games** in the settings.

| | Controller | Keyboard |
|---|---|---|
| Frets | A, B, Y, X, LB | A, S, D, F, G |
| Strum | D-pad up or down | Up, Down or Enter |
| Star power | View (Back) | Space |
| Pause | Menu (Start) | Esc |
| Close | Hold View + Menu | Page Up |

You can change the frets, strum, star power and pause under **Settings, Controls**. On a guitar controller the whammy bar and tilt are there too. The mouse works in all menus: click to pick, right-click to go back.

## Tips

- **New to this, or on a keyboard?** Choose a song, then **Modifiers, All taps**. No strumming needed.
- **Notes and music don't match?** Run **Settings, Calibration** once.
- **Your own songs:** use **My songs, Add folder**. The file window opens behind GTA, so switch to it with Alt+Tab.
- **Driving yourself?** Let someone else drive. GTA gets none of your buttons while Rock Hard is open.

## Show over GTA

The phone and the console each have this setting, in Rock Hard under **Settings, In GTA**. It is on for both, and changes the next time you open Rock Hard. On Linux PengVIn's own menu has it too, under **Pause, Settings, PengVIn, Mods**. On Windows `rock-hard.ini` in the mods folder has it.

| | On | Off |
|---|---|---|
| Speed | Your monitor's | GTA's frame rate |
| Picture | Drawn over the phone or TV | On the phone's or TV's own screen, with GTA's light and reflections |
| Mouse in the menus | Phone and TV | Phone only |

## If something is wrong

These settings are in the same two places. **Run without browser sandbox** is only in PengVIn's menu, or `no_sandbox` in `rock-hard.ini`.

| Problem | Try |
|---|---|
| The picture isn't on the phone or TV | Turn off **show over GTA** for it. Light so strong that the phone can't be seen can hide it from Rock Hard: after 7 seconds it then plays on the phone's own screen until you close it |
| It trails behind the phone, or runs ahead | Raise or lower **Over GTA: tracking** |
| GTA slows down | Lower **Over GTA: frame rate** |
| Notes early or late | Change the **picture delay**: there is one for over GTA, one for the phone's own screen and one for the console's |
| Rock Hard isn't in the console's menu | Check **In the console's games**. Page Up opens it as long as the console is on |
| No icon on the phone | Turn **Icon on the phone** off and on, then restart GTA. Page Up always works |
| It doesn't start | Read `.pengvin/logs/rock-hard.log` in the mods folder, on Windows `rock-hard.log` there. If it mentions the sandbox, turn on **Run without browser sandbox** |

**Other mods:** VISE isn't needed. If it is there, Rock Hard uses its way onto the phone. The phone has room for two apps added without VISE, so Rock Hard and PandaMart should fit side by side.

## Privacy

It only contacts `api.enchor.us`, `files.enchor.us` and `raw.githubusercontent.com`, for songs. Everything else is refused.

## For developers

| Path | What |
|---|---|
| `mod/` | The mod, C++, for PengVIn and in `src/win/` for Windows: phone icon, the console's menu, controls, picture, finding the phone and the TV in GTA's frames |
| `app/` | The program it starts, Electron: draws the game on the phone or TV, over GTA or off screen |
| `game/` | The game: `Bridge/` is the C# engine bridge, `Bridge/wwwroot/` the page |
| `demo/` | A stand-in engine with one test song |
| `test/` | A stand-in for PengVIn, GTA's phone and console, and the player |

`test/run.sh dist/rock-hard` plays through a built mod without GTA. `RH_CONSOLE=1` plays on the console in place of the phone, `RH_OVER=1` over GTA. `test/offscreen.sh` runs it on a virtual screen. `./build.sh --demo` skips the game and packs in one test song. `./package.sh` wraps a finished build for a release, `./package-win.sh` the Windows one.

## Licences

- Rock Hard's own code and pictures are GPL-3.0-or-later, see `LICENSE`. `mod/` uses PengVIn's mod interface.
- `mod/src/grid.h`, the icon on the phone, follows [PandaMart](https://github.com/Leejangh/PandaMart) (GPL-3.0-or-later), which has part of it from [VISE](https://github.com/letilav0/VISE) (MIT, Copyright (c) 2026 letilav0).
- The engine is [YARG.Core](https://github.com/YARC-Official/YARG.Core) and the note art and sounds come from [YARG](https://github.com/YARC-Official/YARG), both LGPL-3.0-or-later. Our one change to YARG.Core is in `game/patches/`. The build writes all notices to `licenses.txt`, linked from the game's credits.
- `mod/logo.png` and the pictures in `mod/console/` show YARG's note art, rendered by the game. The bar at the top of the console's menu is copied from GTA's own picture as you play, and isn't part of this.
- The Windows version is built with [MinHook](https://github.com/TsudaKageyu/minhook) (BSD-2-Clause) and Microsoft's [DirectX-Headers](https://github.com/microsoft/DirectX-Headers) (MIT). Their texts are in the download's `licenses` folder.
- three.js and Electron are MIT. Electron's own notices are in the built `app/` folder.
- Songs are not part of this and keep their own rights. The pictures in `mod/images/` show GTA VI, which belongs to Rockstar Games.

Not made by or affiliated with YARC, Rockstar Games, Take-Two Interactive, Epic Games or Harmonix.
