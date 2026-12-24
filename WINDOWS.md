# Rock Hard on the Windows ports

A first test version. The screens it paints were tried in GTA VI on larp-more-better 0.8.1. Everything else has only run in the stand-in game in `test/win`.

Players: read `README.txt` in the download.

## How it works

`mod/src/rock_hard.cpp` asks everything of PengVIn's one table, `Host`. On Windows `mod/src/win/` fills that table, so the mod itself is the same on both systems.

| File | What |
|---|---|
| `mod/src/win/host.cpp` | The table, `rock-hard.ini`, the log, VISE and ViceHook, and starting up |
| `mod/src/win/gpu.h` | The phone's and the console's screens, and reading GTA's frames, with hooks in Direct3D 12 |
| `mod/src/win/input.h` | Controller, keyboard and mouse |
| `mod/src/win/link.h` | Starts the game's program and talks to it over named pipes |
| `app/main.js` | The same program. Its Windows parts are behind `WINDOWS` |

Different from Linux:

- The icon on the phone needs VISE. F8 works without it.
- The console's menu: Linux checks GTA's picture and paints in the same frame. Here it is known a few frames later, so Rock Hard's tile and page can stay a moment too long.
- Settings are in `rock-hard.ini` in the mods folder. Songs and scores are in `%LOCALAPPDATA%\Rock Hard`.

## Build

**On Windows**, with git, Python and `python -m pip install ziglang`:

    powershell -ExecutionPolicy Bypass -File dev.ps1 install -Mods "C:\path\to\mods"

It compiles `rock-hard.dll` and copies it, the app and the page into a Rock Hard that is already in that folder. It does not rebuild the C# engine, the art or Electron. The top of `dev.ps1` has the other commands.

**On Linux**, with what `README.md` names, and `pip install ziglang`:

    ./build-game.sh && ./build-win.sh

The whole mod is then in `dist-win`: `rock-hard.dll` and the folder `rock-hard`. Both go into the port's `mods` folder.

## Test

    powershell -ExecutionPolicy Bypass -File dev.ps1 test -Script phone -From "C:\path\to\a\finished\mod"

`test/win/fake_port.cpp` is a stand-in for a port with GTA in it, and `fake_dlls.cpp` for its GameInput, ViceHook and VISE. The scripts beside them play through it: `phone`, `console`, `over`, `mouse` and `console-over`. So far this has run only under Wine 9 (with vkd3d-proton, DXVK's `dxgi.dll` and a few missing functions filled in), not on Windows itself.

## Credits

The way onto the screens and to the controller follows [PandaMart](https://github.com/Leejangh/PandaMart) (GPL-3.0-or-later). The hooks are made with [MinHook](https://github.com/TsudaKageyu/minhook) (BSD-2-Clause), built with Microsoft's [DirectX-Headers](https://github.com/microsoft/DirectX-Headers) (MIT).
