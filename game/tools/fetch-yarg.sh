#!/usr/bin/env bash
# Fetch YARG.Core at the pinned commit into vendor/YARG.Core and apply our patches.
#   bash tools/fetch-yarg.sh
# The commit is in YARG_CORE_COMMIT; patches are in patches/ (LGPL: these changes are published
# with the game in source/).
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
COMMIT="$(tr -d '[:space:]' < "$HERE/YARG_CORE_COMMIT")"
DEST="$HERE/vendor/YARG.Core"

if [[ ! -d "$DEST/.git" ]]; then
  mkdir -p "$HERE/vendor"
  git clone -q https://github.com/YARC-Official/YARG.Core.git "$DEST"
fi
git -C "$DEST" fetch -q origin "$COMMIT" 2>/dev/null || git -C "$DEST" fetch -q origin
git -C "$DEST" checkout -q --force "$COMMIT"
git -C "$DEST" clean -qfd
for p in "$HERE"/patches/*.patch; do
  git -C "$DEST" apply --whitespace=nowarn "$p"
  echo "applied $(basename "$p")"
done
echo "YARG.Core ready at $(git -C "$DEST" rev-parse --short HEAD) (+ $(ls "$HERE"/patches/*.patch | wc -l) patch)"

# The YARG game itself (only its gameplay art, sounds and visual code): a partial checkout of the
# pinned commit in YARG_GAME_COMMIT. Converted by tools/build-assets.mjs and tools/build-assets.py.
GAME_COMMIT="$(tr -d '[:space:]' < "$HERE/YARG_GAME_COMMIT")"
GAME="$HERE/vendor/YARG"
if [[ ! -d "$GAME/.git" ]]; then
  git clone -q --filter=blob:none --no-checkout https://github.com/YARC-Official/YARG.git "$GAME"
fi
git -C "$GAME" sparse-checkout init --no-cone
printf '%s\n' '/LICENSE' '/README.md' '/Assets/Art/Meshes/Gameplay/' '/Assets/Art/Textures/Gameplay/' \
  '/Assets/Art/Materials/Gameplay/' '/Assets/StreamingAssets/sfx/' '/Assets/Prefabs/Gameplay/Visual/' \
  '/Assets/Script/Gameplay/Visuals/' '/Assets/Script/Themes/' > "$GAME/.git/info/sparse-checkout"
git -C "$GAME" fetch -q --filter=blob:none origin "$GAME_COMMIT" 2>/dev/null || git -C "$GAME" fetch -q --filter=blob:none origin
git -C "$GAME" checkout -q --force "$GAME_COMMIT"
echo "YARG game assets ready at $(git -C "$GAME" rev-parse --short HEAD)"
