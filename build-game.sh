#!/usr/bin/env bash
# Builds the game itself into game/Bridge/bin/publish/wwwroot. Then run ./build.sh.
# Downloads YARG.Core and YARG's art at the pinned versions, converts the art, and compiles the engine.
# Needs: git with Git LFS, the .NET 10 SDK, Node.js, Python 3 with Pillow, ffmpeg.
set -euo pipefail
cd "$(dirname "$0")/game"
for t in git node npm python3 ffmpeg dotnet; do command -v $t >/dev/null || { echo "$t is missing"; exit 1; }; done
git lfs version >/dev/null 2>&1 || { echo "Git LFS is missing"; exit 1; }
python3 -c "import PIL" 2>/dev/null || { echo "Python's Pillow is missing"; exit 1; }
bash tools/fetch-yarg.sh
git -C vendor/YARG lfs install --local >/dev/null   # for this checkout only, or the files stay stand-ins
git -C vendor/YARG lfs pull --include "Assets/Art/Meshes/Gameplay/**,Assets/Art/Textures/Gameplay/**,Assets/StreamingAssets/sfx/**"
npm install --no-audit --no-fund
node tools/build-assets.mjs
python3 tools/build-assets.py
bash tools/make-licenses.sh
# No debug files and no folder names of this machine in the result.
dotnet publish Bridge -c Release -o Bridge/bin/publish -p:DebugType=none -p:DebugSymbols=false -p:PathMap="$PWD=/game" -p:CompressionEnabled=false
echo "built: game/Bridge/bin/publish/wwwroot"
