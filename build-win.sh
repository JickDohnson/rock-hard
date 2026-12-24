#!/usr/bin/env bash
# Makes the mod for the Windows ports, on Linux: dist-win/rock-hard.dll and dist-win/rock-hard. Both go into the port's mods folder.
#   ./build-win.sh          the real game (run ./build-game.sh first)
#   ./build-win.sh --demo   a test version: the same app with one built-in test song
# Needs what build-win-dll.sh does, and curl, unzip and sha256sum.
set -euo pipefail
cd "$(dirname "$0")"
ELECTRON=45.8.2
SUM=995589212d0daceb6e37e828dcc565765c343aba9bf2b7acbc4f912c8b1be3b3
OUT=${WIN_OUT:-dist-win}
PUBLISHED=game/Bridge/bin/publish/wwwroot
DEMO=0; [ "${1:-}" = --demo ] && DEMO=1
[ -e "$OUT" ] && { echo "$OUT already exists. Move it away first."; exit 1; }
[ $DEMO = 1 ] || [ -d "$PUBLISHED/_framework" ] || { echo "The game isn't built. Run ./build-game.sh first, or ./build-win.sh --demo."; exit 1; }
./build-win-dll.sh .cache/win/out
M="$OUT/rock-hard"
mkdir -p "$M/app" .cache
ZIP=.cache/electron-$ELECTRON-win.zip
[ -f "$ZIP" ] || curl -fL --retry 3 -o "$ZIP" "https://github.com/electron/electron/releases/download/v$ELECTRON/electron-v$ELECTRON-win32-x64.zip"
echo "$SUM  $ZIP" | sha256sum -c - || { echo "The Electron download is damaged. Delete $ZIP and try again."; exit 1; }
unzip -q "$ZIP" -d "$M/app" -x 'locales/*' 'resources/default_app.asar'
unzip -q "$ZIP" 'locales/en-US.pak' -d "$M/app"
mv "$M/app/electron.exe" "$M/app/rock-hard.exe"
cp .cache/win/out/rock-hard.dll "$OUT/"
cp mod/icon.rgba mod/label.rgba mod/console/console-page.bgr mod/console/console-tile.rgba mod/console/console-marks.a8 LICENSE "$M/"
PAGE="$M/app/resources/app/game"
mkdir -p "$PAGE" "$M/licenses"
cp .cache/win/minhook/LICENSE.txt "$M/licenses/MinHook.txt"; cp .cache/win/DirectX-Headers/LICENSE "$M/licenses/DirectX-Headers.txt"; cp mod/VISE-LICENSE.txt "$M/licenses/VISE.txt"
cp mod/README-windows.txt "$OUT/README.txt"
cp app/*.js app/glass.html app/package.json "$M/app/resources/app/"
if [ $DEMO = 1 ]; then cp -r game/Bridge/wwwroot/. demo/. "$PAGE/"; echo "packed in: the test song"
else cp -r "$PUBLISHED/." "$PAGE/"; find "$PAGE" \( -name '*.br' -o -name '*.gz' -o -name '*.pdb' \) -delete; echo "packed in: the game"; fi
du -sh "$OUT"
