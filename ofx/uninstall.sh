#!/usr/bin/env bash
# Remove only the Actinic bundle from /usr/OFX/Plugins; leaves every other
# bundle untouched. Idempotent: exit 0 also when nothing is installed.
set -euo pipefail

DEST_BUNDLE="/usr/OFX/Plugins/ActinicDevelopSpike.ofx.bundle"
if [ -d "$DEST_BUNDLE" ]; then
  rm -rf "$DEST_BUNDLE"
  echo "removed: $DEST_BUNDLE"
else
  echo "nothing to remove: $DEST_BUNDLE absent"
fi
