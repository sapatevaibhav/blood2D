#!/usr/bin/env bash
set -euo pipefail

# Links `tools/blood2d` into ~/.local/bin/blood2d (or $PREFIX/bin/blood2d)
# so you can run bare `blood2d` from any directory.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BIN_DIR="${BLOOD2D_BIN_DIR:-$HOME/.local/bin}"

mkdir -p "$BIN_DIR"
ln -sfn "$SCRIPT_DIR/blood2d" "$BIN_DIR/blood2d"
chmod +x "$SCRIPT_DIR/blood2d"

echo "OK: installed $BIN_DIR/blood2d -> $SCRIPT_DIR/blood2d"
case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *)
    echo "Add to your PATH:"
    echo "  export PATH=\"$BIN_DIR:\$PATH\""
    ;;
esac
echo "Run: blood2d doctor"
