#!/usr/bin/env bash
# Installs the current build into Decky and restarts it (the Steam UI reloads briefly).
# Needs sudo: the plugins folder belongs to root.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="bc250-pico-bridge"
DEST="${DECKY_PLUGINS:-$HOME/homebrew/plugins}/$NAME"
[ -f "$ROOT/dist/index.js" ] || { echo "run scripts/build.sh first" >&2; exit 1; }

echo "==> installing to $DEST"
sudo rm -rf "$DEST"
sudo mkdir -p "$DEST/dist"
sudo install -m 644 "$ROOT/plugin.json" "$ROOT/package.json" "$ROOT/main.py" "$ROOT/README.md" "$DEST/"
sudo install -m 644 "$ROOT/../LICENSE" "$DEST/LICENSE"
sudo install -m 644 "$ROOT/dist/index.js" "$DEST/dist/"
sudo mkdir -p "$DEST/py_modules/ps250"
sudo install -m 644 "$ROOT"/py_modules/ps250/*.py "$DEST/py_modules/ps250/"
# Like claude-deck: the files belong to the user so a rebuilt dist/index.js can be copied
# without sudo; the folder and plugin.json stay root-owned as Decky expects.
sudo chown -R "$USER":"$USER" "$DEST"
sudo chown root:root "$DEST" "$DEST/plugin.json"
echo "==> restarting Decky Loader"
sudo systemctl restart plugin_loader
echo "done"
