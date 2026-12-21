#!/usr/bin/env bash
# Remove only the Actinic bundles from /usr/OFX/Plugins; leaves every other
# bundle untouched. Idempotent: exit 0 also when nothing is installed. Removes
# the Phase 1 spike bundle too, if a stale copy is present.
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
