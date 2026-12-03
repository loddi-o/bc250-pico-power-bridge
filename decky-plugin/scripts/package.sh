#!/usr/bin/env bash
# Builds the ZIP that Decky installs (Settings > Developer > Install plugin from ZIP):
#   <OUT>/bc250-pico-bridge-v<version>.zip   with a single root folder "bc250-pico-bridge/"
# usage: scripts/package.sh [OUT_DIR]      (default: decky-plugin/out)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/out}"
NAME="bc250-pico-bridge"
cd "$ROOT"
VERSION="$(python3 -c 'import json; print(json.load(open("package.json"))["version"])')"
[ -f dist/index.js ] || { echo "dist/index.js missing: run scripts/build.sh first" >&2; exit 1; }

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
mkdir -p "$STAGE/$NAME/dist" "$OUT"
cp plugin.json package.json main.py README.md "$STAGE/$NAME/"
mkdir -p "$STAGE/$NAME/py_modules"
cp -r py_modules/ps250 "$STAGE/$NAME/py_modules/"
find "$STAGE" -name __pycache__ -prune -exec rm -rf {} +
find "$STAGE" -name __pycache__ -prune -exec rm -rf {} +
cp ../LICENSE "$STAGE/$NAME/LICENSE"
cp dist/index.js "$STAGE/$NAME/dist/"

ZIP="$(cd "$OUT" && pwd)/$NAME-v$VERSION.zip"
rm -f "$ZIP"
(cd "$STAGE" && python3 -I -m zipfile -c "$ZIP" "$NAME")
echo "==> $ZIP"
python3 -I -m zipfile -l "$ZIP"
