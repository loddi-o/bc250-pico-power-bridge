#!/usr/bin/env bash
# Typecheck, backend tests and bundle: produces dist/index.js
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
source scripts/env.sh
if ! command -v pnpm >/dev/null; then
  bash scripts/setup-node.sh
  source scripts/env.sh
fi
[ -d node_modules ] || pnpm install --frozen-lockfile

echo "==> typecheck";      pnpm run typecheck
echo "==> backend tests";  python3 -m unittest discover -s tests
echo "==> bundle";         pnpm run build
echo "OK: dist/index.js ready"
