#!/usr/bin/env bash
# Install the built Actinic bundle into /usr/OFX/Plugins (no sudo: the
# directory is user-owned). Idempotent: removes only the Actinic bundle and
# copies the fresh one; running twice leaves exactly one up-to-date copy.
# Usage: ofx/install.sh [BUILD_DIR]   (default: ofx/build)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${1:-$SCRIPT_DIR/build}"
SRC_BUNDLE="$BUILD_DIR/ActinicDevelopSpike.ofx.bundle"
OFX_FILE="$SRC_BUNDLE/Contents/Linux-x86-64/ActinicDevelopSpike.ofx"
DEST_ROOT="/usr/OFX/Plugins"
DEST_BUNDLE="$DEST_ROOT/ActinicDevelopSpike.ofx.bundle"

if [ ! -f "$OFX_FILE" ]; then
  echo "error: $OFX_FILE not found; build first (see ofx/README.md)" >&2
  exit 1
fi

mkdir -p "$DEST_ROOT"
rm -rf "$DEST_BUNDLE"
cp -R "$SRC_BUNDLE" "$DEST_BUNDLE"

echo "installed: $DEST_BUNDLE"
echo "built  sha256: $(sha256sum "$OFX_FILE" | cut -d' ' -f1)"
echo "install sha256: $(sha256sum "$DEST_BUNDLE/Contents/Linux-x86-64/ActinicDevelopSpike.ofx" | cut -d' ' -f1)"
strings "$DEST_BUNDLE/Contents/Linux-x86-64/ActinicDevelopSpike.ofx" | grep -m1 actinic-p1- || true
