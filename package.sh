#!/usr/bin/env bash
# Wraps the built mod for a release: release/rock-hard-<version>-linux-x64.tar.gz and its checksum.
# It unpacks to one folder, rock-hard, that goes into PengVIn's mods folder as it is.
# Run ./build-game.sh and ./build.sh first.
set -euo pipefail
cd "$(dirname "$0")"
[ -f dist/rock-hard/rock_hard.so ] || { echo "Nothing is built. Run ./build.sh first."; exit 1; }
[ -d dist/rock-hard/app/resources/app/game/_framework ] || { echo "dist holds the demo. Build the real game for a release."; exit 1; }
cmp -s mod/mod.toml dist/rock-hard/mod.toml || { echo "mod.toml changed since the build. Build again."; exit 1; }
VERSION="$(sed -n 's/^version = "\(.*\)"/\1/p' mod/mod.toml)"
NAME="rock-hard-$VERSION-linux-x64.tar.gz"
mkdir -p release
tar --sort=name --owner=0 --group=0 --numeric-owner -C dist -cf - rock-hard | gzip -n -9 > "release/$NAME"
(cd release && sha256sum "$NAME" | tee "$NAME.sha256.txt")
du -h "release/$NAME" | cut -f1
