"""Capture/check original NegPy CPU outputs; no photographic math is implemented here."""

import argparse
import dataclasses
import hashlib
import json
import subprocess
from pathlib import Path

PIN = "95003af8f82a1f9e2fc284b3456f0b4cbff2e667"


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    source = args.source.resolve()
    revision = subprocess.check_output(
        ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != PIN or subprocess.check_output(
        ["git", "-C", str(source), "status", "--porcelain", "--untracked-files=no"]
    ):
        raise SystemExit("Expected an unmodified pinned NegPy checkout")
    import sys

    sys.path.insert(0, str(source))
    import numpy as np
    from negpy.domain.interfaces import PipelineContext
    from negpy.features.exposure.processor import (
        NormalizationProcessor,
        PhotometricProcessor,
    )
    from negpy.features.exposure.models import ExposureConfig
    from negpy.features.process.models import ProcessConfig
    from negpy.kernel.image.logic import working_oetf_encode

    # Prepared transmittance, not a simulated film exposure or a scanner characterization.
    ramp = np.geomspace(0.001, 1.0, 64, dtype=np.float32)
    gray = np.broadcast_to(ramp[None, :, None], (64, 64, 3)).copy()
    chromatic = gray * np.array([0.85, 0.58, 0.33], dtype=np.float32)
    edge = chromatic.copy()
    edge[0, :4] = [[0, 0, 0], [-0.1, -0.1, -0.1], [1.2, 1.2, 1.2], [1e-8, 1e-8, 1e-8]]
    outputs = {}
    configs = {}
    measurements = {}
    for name, image in [("gray", gray), ("chromatic", chromatic), ("edge", edge)]:
        outputs[name + "_input"] = image
        ctx = PipelineContext(original_size=(64, 64), scale_factor=1.0)
        process = ProcessConfig()
        normalized = NormalizationProcessor(process).process(image, ctx)
        outputs[name + "_normalized"] = normalized
        measurements[name] = {
            k: repr(v)
            for k, v in ctx.metrics.items()
            if k
            in [
                "log_bounds",
                "log_bounds_base",
                "norm_density_range",
                "neutral_axis_refs",
                "metered_anchor",
                "textural_range",
                "scan_clip_fractions",
            ]
        }
        for profile in ["neutral", "ilford_fb_classic", "kodak_endura"]:
            # Registry rejects misspelled fixtures rather than silently falling back.
            from negpy.features.exposure.papers import PAPER_PROFILES

            if profile not in PAPER_PROFILES:
                raise SystemExit(f"Unknown profile: {profile}")
            exposure = ExposureConfig(paper_profile=profile)
            rendered = PhotometricProcessor(exposure).process(normalized.copy(), ctx)
            outputs[name + "_" + profile + "_linear"] = rendered
            outputs[name + "_" + profile + "_encoded"] = working_oetf_encode(rendered)
            configs[profile] = dataclasses.asdict(exposure)
    for key, value in outputs.items():
        if not np.isfinite(value).all():
            raise SystemExit(f"Non-finite output: {key}")
    metadata = {
        "negpy_commit": revision,
        "numpy": np.__version__,
        "process": dataclasses.asdict(process),
        "exposure": configs,
        "analysis_measurements": measurements,
        "encoding": "linear and Adobe RGB working OETF (563/256), no ICC/export transform",
        "atol": 1e-6,
        "rtol": 1e-6,
        "arrays": {
            k: {
                "shape": list(v.shape),
                "dtype": str(v.dtype),
                "sha256": hashlib.sha256(v.tobytes()).hexdigest(),
            }
            for k, v in outputs.items()
        },
    }
    if args.check:
        recorded = json.loads((args.destination / "reference.json").read_text())
        for key in ["negpy_commit", "process", "exposure", "encoding", "atol", "rtol"]:
            if recorded[key] != json.loads(json.dumps(metadata[key], default=str)):
                raise SystemExit(f"Fixture metadata differs: {key}")
        expected = np.load(args.destination / "reference.npz", allow_pickle=False)
        if set(expected.files) != set(outputs):
            raise SystemExit("Fixture keys differ")
        errors = {}
        for key, value in outputs.items():
            if value.shape != expected[key].shape or value.dtype != expected[key].dtype:
                raise SystemExit(f"Shape or dtype differs: {key}")
            delta = np.abs(value.astype(np.float64) - expected[key])
            np.testing.assert_allclose(
                value, expected[key], atol=1e-6, rtol=1e-6, err_msg=key
            )
            errors[key] = {
                "max": float(delta.max()),
                "p99": float(np.percentile(delta, 99)),
            }
        print(json.dumps({"status": "passed", "errors": errors}, indent=2))
    else:
        args.destination.mkdir(parents=True, exist_ok=True)
        np.savez_compressed(args.destination / "reference.npz", **outputs)
        (args.destination / "reference.json").write_text(
            json.dumps(metadata, indent=2, default=str) + "\n"
        )
        print(f"Captured {len(outputs)} arrays from original NegPy")


if __name__ == "__main__":
    main()
