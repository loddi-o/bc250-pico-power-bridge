# Source me: puts a user-space Node/pnpm on PATH (no sudo, nothing installed system-wide).
# Reuses the toolchain of claude-deck if present, otherwise scripts/setup-node.sh installs one.
TOOLS="${BC250PB_TOOLS:-${CLAUDE_DECK_TOOLS:-$HOME/.cache/claude-deck-build}}"
if [ -x "$TOOLS/node/bin/node" ]; then
  export PATH="$TOOLS/node/bin:$PATH"
fi
