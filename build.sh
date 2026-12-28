#!/usr/bin/env bash
# Makes the whole mod as one folder: dist/rock-hard. Copy that folder into PengVIn's mods folder.
#   ./build.sh          the real game (run ./build-game.sh first)
#   ./build.sh --demo   a test version: the same app with one built-in test song
# Needs: bash, curl, unzip, sha256sum, and g++ 11 or newer (or CXX="zig c++ -target x86_64-linux-gnu.2.31").
set -euo pipefail
cd "$(dirname "$0")"
ELECTRON=45.8.2
SUM=fac4e412c83c71d4fe78c098aba46486db84e76e7511bce28dfe914ee2c737a3
OUT=dist/rock-hard
PUBLISHED=game/Bridge/bin/publish/wwwroot
DEMO=0; [ "${1:-}" = --demo ] && DEMO=1
[ -e dist ] && { echo "dist already exists. Move it away first."; exit 1; }
[ $DEMO = 1 ] || [ -d "$PUBLISHED/_framework" ] || { echo "The game isn't built. Run ./build-game.sh first, or ./build.sh --demo."; exit 1; }

mkdir -p "$OUT/app" .cache
ZIP=.cache/electron-$ELECTRON.zip
[ -f "$ZIP" ] || curl -fL --retry 3 -o "$ZIP" "https://github.com/electron/electron/releases/download/v$ELECTRON/electron-v$ELECTRON-linux-x64.zip"
echo "$SUM  $ZIP" | sha256sum -c - || { echo "The Electron download is damaged. Delete $ZIP and try again."; exit 1; }
unzip -q "$ZIP" -d "$OUT/app"
mv "$OUT/app/electron" "$OUT/app/rock-hard"
rm -f "$OUT/app/resources/default_app.asar"
find "$OUT/app/locales" -name '*.pak' ! -name 'en-US.pak' -delete

${CXX:-g++} -std=c++20 -O2 -s -Wall -Wextra -shared -fPIC -fvisibility=hidden -static-libstdc++ -static-libgcc -Wl,--version-script=mod/src/exports.map mod/src/rock_hard.cpp -o "$OUT/rock_hard.so" -pthread
${CXX:-g++} -std=c++20 -O2 -s -Wall -Wextra -static-libstdc++ -static-libgcc app/over.cpp -o "$OUT/app/over"
cp mod/mod.toml mod/icon.png mod/icon.rgba mod/label.rgba mod/console/console-page.bgr mod/console/console-tile.rgba mod/console/console-marks.a8 mod/README.md LICENSE mod/VISE-LICENSE.txt "$OUT/"
mkdir -p "$OUT/images" && cp mod/images/*.jpg "$OUT/images/"       # shown beside the readme in PengVIn's Mods page
PAGE="$OUT/app/resources/app/game"
mkdir -p "$PAGE"
cp app/*.js app/glass.html app/package.json "$OUT/app/resources/app/"
if [ $DEMO = 1 ]; then cp -r game/Bridge/wwwroot/. demo/. "$PAGE/"; echo "packed in: the test song"
else cp -r "$PUBLISHED/." "$PAGE/"; find "$PAGE" \( -name '*.br' -o -name '*.gz' -o -name '*.pdb' \) -delete; echo "packed in: the game"; fi
du -sh "$OUT"
