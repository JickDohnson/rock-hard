#!/usr/bin/env bash
# Wraps the Windows version for a release: release/rock-hard-<version>-windows-x64.zip and its checksum.
# It holds rock-hard.dll, the folder rock-hard and README.txt. Run ./build-game.sh and ./build-win.sh first.
set -euo pipefail
cd "$(dirname "$0")"
[ -f dist-win/rock-hard.dll ] || { echo "Nothing is built. Run ./build-win.sh first."; exit 1; }
[ -d dist-win/rock-hard/app/resources/app/game/_framework ] || { echo "dist-win holds the demo. Build the real game for a release."; exit 1; }
VERSION="$(sed -n 's/^version = "\(.*\)"/\1/p' mod/mod.toml)"
grep -aqF "Rock Hard $VERSION for Windows" dist-win/rock-hard.dll || { echo "rock-hard.dll isn't version $VERSION. Build again."; exit 1; }
NAME="rock-hard-$VERSION-windows-x64.zip"
mkdir -p release
python3 - "release/$NAME" <<'END'
import os, sys, zipfile
own = {"rock-hard.dll", "rock-hard", "README.txt"}
extra = set(os.listdir("dist-win")) - own
if extra: sys.exit(f"dist-win holds more than the mod: {', '.join(sorted(extra))}")
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for path in sorted(os.path.join(d, f) for d, _, files in os.walk("dist-win") for f in files):
        entry = zipfile.ZipInfo(os.path.relpath(path, "dist-win"), (2026, 1, 1, 0, 0, 0))      # the builder's clock isn't in it
        entry.compress_type, entry.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
        with open(path, "rb") as f: z.writestr(entry, f.read())
END
(cd release && sha256sum "$NAME" | tee "$NAME.sha256.txt")
du -h "release/$NAME" | cut -f1
