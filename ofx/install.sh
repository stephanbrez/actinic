#!/usr/bin/env bash
# Install the built Actinic Develop bundle into /usr/OFX/Plugins (no sudo: the
# directory is user-owned). Idempotent: removes only the Actinic bundles and
# copies the fresh one; running twice leaves exactly one up-to-date copy. The
# Phase 1 spike bundle is removed when present (VAL-OFX-001).
# Usage: ofx/install.sh [BUILD_DIR]   (default: ofx/build)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${1:-$SCRIPT_DIR/build}"
SRC_BUNDLE="$BUILD_DIR/ActinicDevelop.ofx.bundle"
OFX_FILE="$SRC_BUNDLE/Contents/Linux-x86-64/ActinicDevelop.ofx"
DEST_ROOT="/usr/OFX/Plugins"
DEST_BUNDLE="$DEST_ROOT/ActinicDevelop.ofx.bundle"
SPIKE_BUNDLE="$DEST_ROOT/ActinicDevelopSpike.ofx.bundle"

if [ ! -f "$OFX_FILE" ]; then
  echo "error: $OFX_FILE not found; build first (see ofx/README.md)" >&2
  exit 1
fi

mkdir -p "$DEST_ROOT"
if [ -d "$SPIKE_BUNDLE" ]; then
  rm -rf "$SPIKE_BUNDLE"
  echo "removed Phase 1 spike bundle: $SPIKE_BUNDLE"
fi
rm -rf "$DEST_BUNDLE"
cp -R "$SRC_BUNDLE" "$DEST_BUNDLE"

echo "installed: $DEST_BUNDLE"
echo "built  sha256: $(sha256sum "$OFX_FILE" | cut -d' ' -f1)"
echo "install sha256: $(sha256sum "$DEST_BUNDLE/Contents/Linux-x86-64/ActinicDevelop.ofx" | cut -d' ' -f1)"
strings "$DEST_BUNDLE/Contents/Linux-x86-64/ActinicDevelop.ofx" | grep -m1 actinic-p2- || true
