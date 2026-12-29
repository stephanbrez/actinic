#!/usr/bin/env bash
set -euo pipefail

DEST_ROOT="/usr/OFX/Plugins"
for NAME in ActinicDevelop.ofx.bundle ActinicDevelopSpike.ofx.bundle; do
  if [ -d "$DEST_ROOT/$NAME" ]; then
    rm -rf "$DEST_ROOT/$NAME"
    echo "removed: $DEST_ROOT/$NAME"
  else
    echo "nothing to remove: $DEST_ROOT/$NAME absent"
  fi
done
