# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "tifffile"]
# ///
"""Generate the synthetic 'transformed' frame for the ingestion dry-run.

Derives it deterministically from committed evidence: the documented
transform (calibration-valid.json) applied to the harness base frame
decoded on the export level grid (level = code / 64, normalized =
level / 1023), written back on that grid (codes = round(level) * 64,
matching the measured ExportFrame quantization). Decoding the base as
raw code / 65535 instead carries a 65472/65535 scale bias (fixed
2026-12-19, VAL-ORACLE-002). Synthetic demo input only — never a plugin
render.
"""

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import frame_check

# shortcut: BASE is a local harness export (docs/phase1/evidence is not committed); regenerate after running host_harness.py and point BASE at its base-0.tif.
BASE = Path("docs/phase1/evidence/host-harness-20261219T020008Z/frames/base-0.tif")
CAL = Path("fixtures/phase1/calibration-valid.json")
OUT = Path("tools/phase1/ingest_selftest/synthetic-transformed.tif")


def main() -> None:
    base = frame_check.read_frame(BASE)
    cal = frame_check.Calibration.from_json(CAL)
    lvl = frame_check.apply_transform(
        frame_check._pipeline_levels(base) / 1023.0, cal
    )
    codes = np.round(lvl) * 64
    frame_check._write_tiff16_codes(OUT, codes)
    print(f"wrote {OUT}")


if __name__ == "__main__":
    main()
