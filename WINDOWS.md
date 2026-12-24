# Rock Hard on the Windows ports

Works in GTA VI 1.0.2.1 on VODKA 0.9.2 without VISE: on the phone and on the in-game console's TV, each on its own screen and over GTA, with the icon on the phone, songs, and controller, keyboard and mouse. Earlier only the screens were tried, on larp-more-better 0.8.1.

Not tried in GTA: VISE, larp-more-better with the whole mod, HDR, display scaling other than 100%, more than one monitor, a PlayStation controller, frame generation with the overlay, "Add folder" and "Add .sng".

Players: read `README.txt` in the download. It is `mod/README-windows.txt` here.

What was learned in the game:

- **Two threads and one page.** The controller's tables are changed from GTA's thread and from ours. One made the page read-only again while the other still wrote, and GTA crashed at the start, now and then. `swap_slot` has a lock for that.
- **A busy card.** In a song GTA drew the phone 47 times a second and got about 27 pictures, nearly all too late. With `go_first`, which puts the program's processes a step ahead of GTA's, 36 to 39 of 42 were in time, and GTA lost about 5 frames a second. One run each. In a song the log says how long each step takes ("RH phone", "RH pictures").
- **Over GTA.** Every frame is read and numbered. `glass.js` glides on between them, which is usual, or goes by whole frames as GTA's phone does (`glass_steps`). In the stand-in game the steps are a little closer (1.4 pixels off against 2.3 in quick movement, 0.5 against 0.55 in slow), but in GTA they looked worse. A little sway is left. If there is a file `track.txt` in the `rock-hard` folder, the mod writes into it where the phone's corners were in each frame, to tune this with.
- **The mouse.** VODKA reads it as raw input, on a thread and a hidden window of its own, so the camera turned while Rock Hard was open. `input.h` hooks `GetRawInputData` and `GetRawInputBuffer` for that, and keeps the port from `SetCursorPos` and `ClipCursor` meanwhile.
- **One press, several times.** VODKA makes a controller of keys and clicks, and tells of it up to half a second later. So what goes down right after Rock Hard opens or closes counts for nothing until it is let go (`Controls` in `rock_hard.cpp`).

## How it works

`mod/src/rock_hard.cpp` asks everything of PengVIn's one table, `Host`. On Windows `mod/src/win/` fills that table, so the mod itself is the same on both systems.

| File | What |
|---|---|
| `mod/src/win/host.cpp` | The table, `rock-hard.ini`, the log, VISE and ViceHook, and starting up |
| `mod/src/win/gpu.h` | The phone's and the console's screens, and reading GTA's frames, with hooks in Direct3D 12 |
| `mod/src/win/input.h` | Controller, keyboard and mouse |
| `mod/src/win/natives.h` | Finds GTA in the port, and hears the phone's script calls, for the icon |
| `mod/src/win/link.h` | Starts the game's program and talks to it over named pipes |
| `app/main.js` | The same program. Its Windows parts are behind `WINDOWS` |

Different from Linux:

- The icon on the phone comes the same way as on Linux (`grid.h`), but `win/natives.h` listens to the phone's calls, as PandaMart's DLL does. Where `vise_core.dll` is loaded it does nothing, and VISE adds the icon. It is only for build 1794606036 (1.0.2.1), and stays off after a crash as on Linux.
- The console's menu: Linux checks GTA's picture and paints in the same frame. Here it is known a few frames later, so Rock Hard's tile and page can stay a moment too long.
- The settings under Settings, In GTA are kept in `rock-hard.ini` in the mods folder. On Linux PengVIn keeps them (`mod/src/settings.h`), and has them in GTA's menu too. Songs and scores are in `%LOCALAPPDATA%\Rock Hard`.

## Build

**On Windows**, with git, Python and `python -m pip install ziglang`:

    powershell -ExecutionPolicy Bypass -File dev.ps1 install -Mods "C:\path\to\mods"

It compiles `rock-hard.dll` and copies it, the app and the page into a Rock Hard that is already in that folder. It does not rebuild the C# engine, the art or Electron. The top of `dev.ps1` has the other commands.

**On Linux**, with what `README.md` names, and `pip install ziglang`:

    ./build-game.sh && ./build-win.sh

The whole mod is then in `dist-win`: `rock-hard.dll` and the folder `rock-hard`. Both go into the port's `mods` folder.

## Test

    powershell -ExecutionPolicy Bypass -File dev.ps1 test -Script phone -From "C:\path\to\a\finished\mod"

`test/win/fake_port.cpp` is a stand-in for a port with GTA in it, `fake_dlls.cpp` for its GameInput, ViceHook and VISE, and `fake_phone.h` for GTA's phone. The scripts beside them play through it:

| Script | What |
|---|---|
| `phone`, `console` | On their own screens |
| `over`, `console-over`, `mouse` | Over GTA |
| `settings`, `settings-tv` | The tab "In GTA" in the settings. The page needs `globalThis.SETUP = 1` before `hooks.js` |
| `camera` | GTA gets no mouse while Rock Hard is open |
| `icon`, `first`, `reopen` | The icon without VISE. Needs `RH_NOVISE=1` |
| `pace` | How well a song keeps up. `RH_LOAD=30` keeps the card busy, `RH_BUSY=8` the processor, `RH_PAUSE` is the ms between frames |
| `track` | With `track.py`: how far the overlay is from the phone, measured on the screen. Needs `globalThis.FLAT = 1` before `hooks.js` |

All of these passed on Windows. After the last changes (the double presses, and the icon's first time) only `reopen` and `first` were run again. A script's keys (`down`) go to the window in use: don't type meanwhile, or use `press`. On Linux it runs under Wine 9 (with vkd3d-proton, DXVK's `dxgi.dll` and a few missing functions filled in), which the newer scripts have not been tried with.

## Credits

The way onto the screens and to the controller follows [PandaMart](https://github.com/Leejangh/PandaMart) (GPL-3.0-or-later), and so does the icon, which has part of it from [VISE](https://github.com/letilav0/VISE) (MIT, `mod/VISE-LICENSE.txt`). The hooks are made with [MinHook](https://github.com/TsudaKageyu/minhook) (BSD-2-Clause), built with Microsoft's [DirectX-Headers](https://github.com/microsoft/DirectX-Headers) (MIT).
