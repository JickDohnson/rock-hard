#!/usr/bin/env bash
# Write Bridge/wwwroot/licenses.txt and copy the YARG.Core patches to Bridge/wwwroot/source/,
# so every build of the game ships the notices and the changed source the LGPL asks for.
#   bash tools/make-licenses.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
Y="$HERE/vendor/YARG.Core"
OUT="$HERE/Bridge/wwwroot"
COMMIT="$(tr -d '[:space:]' < "$HERE/YARG_CORE_COMMIT")"

mkdir -p "$OUT/source"
rm -f "$OUT/source/"*.patch
cp "$HERE"/patches/*.patch "$OUT/source/"

{
  echo "Rock Hard: third-party licenses"
  echo "================================"
  echo
  echo "Gameplay engine: YARG.Core, https://github.com/YARC-Official/YARG.Core"
  echo "Version: commit $COMMIT, licensed under the GNU Lesser General Public License v3.0 or later."
  echo
  echo "This game uses YARG.Core with one small change so it runs as WebAssembly:"
  for p in "$HERE"/patches/*.patch; do echo "  source/$(basename "$p")"; done
  echo "To rebuild it: check out that commit and apply the patch above (git apply)."
  echo "YARG.Core ships as its own file, _framework/YARG.Core.wasm, and can be replaced"
  echo "with your own build of the same commit."
  echo
  echo "Note and fret models, textures and sound effects: YARG, https://github.com/YARC-Official/YARG"
  echo "Version: commit $(tr -d '[:space:]' < "$HERE/YARG_GAME_COMMIT"), licensed under the GNU Lesser General"
  echo "Public License v3.0 or later (same license text as below). Used from YARG's Circular theme:"
  echo "  Assets/Art/Meshes/Gameplay (notes, frets), Assets/Art/Textures/Gameplay (notes, frets,"
  echo "  particles, track, rock meter, score box), Assets/StreamingAssets/sfx (miss, overstrum,"
  echo "  star power, star sounds)."
  echo "Changes: models converted from FBX to JSON geometry (assets/models.json), textures resized and"
  echo "converted to WebP (assets/tex/), sounds converted to MP3 (assets/sfx/). Nothing else was edited."
  echo "The conversion scripts are tools/build-assets.mjs and tools/build-assets.py in the game's source."
  echo
  echo "3D rendering: three.js, https://threejs.org, MIT License (vendor/three/LICENSE)."
  echo "Ogg Vorbis decoding (Rock Band songs the browser can't decode itself): @wasm-audio-decoders/ogg-vorbis"
  echo "0.1.20 and @wasm-audio-decoders/common, MIT License, Copyright (c) Ethan Halsall, with libvorbis and libogg"
  echo "(BSD 3-Clause, Copyright (c) Xiph.Org Foundation) compiled to WebAssembly (vendor/ogg-vorbis.js,"
  echo "vendor/ogg-vorbis.LICENSE). Its Ogg parser, codec-parser 2.5.0 (https://github.com/eshaz/codec-parser),"
  echo "is under the GNU Lesser General Public License v3.0 or later; it ships unminified as its own file,"
  echo "vendor/codec-parser.js, so it can be read and replaced (its license: vendor/codec-parser.LICENSE)."
  echo
  echo "Libraries YARG.Core uses, all under the MIT License (full texts below): Newtonsoft.Json 13.0.3"
  echo "(_framework/Newtonsoft.Json.wasm, Copyright (c) 2007 James Newton-King, https://github.com/JamesNK/Newtonsoft.Json),"
  echo "DryWetMIDI 7.0.0 (_framework/Melanchall.DryWetMidi.wasm, Copyright (c) 2018 Maxim Dobroselsky,"
  echo "https://github.com/melanchall/drywetmidi) and ZString 2.5.1 (_framework/ZString.wasm, Copyright (c) 2020"
  echo "Cysharp, Inc., https://github.com/Cysharp/ZString)."
  echo ".NET 10 (_framework/dotnet.*, Microsoft.*.wasm, netstandard.wasm, System.*.wasm), MIT License, Copyright (c)"
  echo ".NET Foundation and Contributors, https://github.com/dotnet/dotnet. Its own third-party notices are below too."
  echo
  echo "YARG.Core includes the Moonscraper chart parser, under the BSD 3-Clause License:"
  echo
  cat "$Y/YARG.Core/MoonscraperChartParser/LICENSE"
  echo
  echo
  echo "===== MIT License (three.js) ====="
  echo
  cat "$HERE/node_modules/three/LICENSE"
  echo
  echo
  cat "$HERE/licenses/engine-libraries.txt"
  echo
  echo
  cat "$HERE/licenses/dotnet.txt"
  echo
  echo
  echo "===== Ogg Vorbis decoder (vendor/ogg-vorbis.LICENSE) ====="
  echo
  cat "$HERE/licenses/ogg-vorbis.txt"
  echo
  echo
  echo "===== GNU LESSER GENERAL PUBLIC LICENSE (YARG.Core) ====="
  echo
  cat "$Y/LICENSE"
  echo
  echo "===== GNU GENERAL PUBLIC LICENSE (incorporated by the LGPL above) ====="
  echo
  cat "$HERE/licenses/gpl-3.0.txt"
} | tr -d '\r' > "$OUT/licenses.txt"
echo "wrote $(wc -l < "$OUT/licenses.txt") lines to Bridge/wwwroot/licenses.txt"
