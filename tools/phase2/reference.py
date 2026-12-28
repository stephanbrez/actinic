"""Capture/check NegPy normalization-stage goldens for the Phase 2 C++ port.

Calls the pinned NegPy code (NormalizationProcessor and the functions it calls);
no photographic math is implemented here. Mirrors tools/phase0/reference.py:
pin/dirty guard, capture only via explicit flag, --check never writes.

Run with the pinned venv (uv sync --project cache/phase0/negpy --locked --group dev):

  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/reference.py cache/phase0/negpy fixtures/phase2 --capture
  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/reference.py cache/phase0/negpy fixtures/phase2 --check

Every case uses fixed calibration with non-zero local floors (NegPy treats all-zero
local_floors as uninitialized and would auto-analyze, process/models.py
is_local_initialized), and `analyze_log_exposure_bounds_from_log` is patched to
raise for the whole run, so any automatic bounds analysis aborts the tool.

Real-scan mode (--scans DIR, VAL-REF-003): captures local goldens for user-supplied
linear scans (cache/phase2-scans/) into a gitignored destination
(cache/phase2-real-goldens/). Per scan and config, NegPy's own automatic analysis
runs once with the config's crosstalk settings to derive bounds
(context.metrics['pre_trim_bounds']); those bounds become the golden config's fixed
local_floors/local_ceils, and the golden run itself re-runs with analysis patched to
raise. The npz is written member-by-member with zip64 (a 22 MP scan is ~800 MB per
stage array), stored uncompressed.
"""

import argparse
import contextlib
import dataclasses
import hashlib
import json
import subprocess
import sys
import zipfile
from pathlib import Path
from types import SimpleNamespace

PIN = "95003af8f82a1f9e2fc284b3456f0b4cbff2e667"

TOLERANCE = {"abs": 1e-6, "rel": 1e-6}

PROVENANCE = {
    "input": "the synthetic linear transmittance image fed to the processor, float32 (H, W, 3)",
    "open_log": "negpy_core.log_density_open(input f32) - the first call of "
    "NormalizationProcessor.process (negpy/features/exposure/processor.py; kernel "
    "negpy_core/src/analysis.rs log_density_open: NaN/-inf -> log10(1e-6), +inf -> log10(1) = 0, "
    "floor 1e-6, no upper clamp)",
    "unmixed_log": "unmix_log_image(open_log, effective_crosstalk_matrix(config, "
    "context.process_mode)) (negpy/features/exposure/normalization.py unmix_log_image); "
    "an identity copy of open_log when the effective matrix is None (unmix_log_image returns "
    "the input unchanged then)",
    "normalized": "the return value of NormalizationProcessor(config).process(image, context) "
    "(negpy/features/exposure/processor.py), i.e. negpy_core.normalize_log_image on the unmixed "
    "log with the final bounds (kernel analysis.rs normalize_log_image: f32 bounds, f64 division, "
    "|span| < 1e-6 guard, unclamped)",
    "pre_trim_bounds": "context.metrics['pre_trim_bounds'], set by NormalizationProcessor.process: "
    "the resolve_bounds_detailed(config, analyze) result (negpy/features/exposure/normalization.py) "
    "before the white/black point trims",
    "final_bounds": "context.metrics['final_bounds'], set by NormalizationProcessor.process: the "
    "pre-trim bounds after floors += white_point_offset + white_point_trim_<channel> and "
    "ceils += black_point_offset + black_point_trim_<channel> "
    "(per_channel_point_offsets, negpy/features/process/models.py)",
    "effective_crosstalk_matrix": "effective_crosstalk_matrix(config, context.process_mode) "
    "(negpy/features/exposure/normalization.py): (1-s)I + sM with rows divided by "
    "max(row_sum, 1e-6), or None when strength <= 0 or the profile's crosstalk_process does not "
    "match the render mode (the B&W gate)",
    "no_analysis": "analyze_log_exposure_bounds_from_log is patched to raise in both "
    "negpy.features.exposure.processor and negpy.features.exposure.normalization for the whole "
    "run (capture and check), and every config asserts is_local_initialized before processing",
}

NO_ANALYSIS_PROOF = (
    "Per case: config.is_local_initialized asserted true before processing, and "
    "analyze_log_exposure_bounds_from_log patched to raise for the whole run, so process() "
    "aborts if any automatic bounds analysis were attempted. Recorded per case as "
    "'no_analysis_ran' with 'is_local_initialized'."
)

PORT_INPUTS = (
    "For the C++ port each case needs only its 'config' object here (the full ProcessConfig as "
    "JSON, language-neutral) plus the '<case>_input' array from goldens.npz. The stage chain is "
    "input -> open_log -> unmixed_log -> normalized with the final bounds; "
    "'effective_crosstalk_matrix' is the resolved unmix (null = identity). crosstalk.json holds "
    "the bundled profile data extracted with NegPy's own CrosstalkProfiles parser."
)


LOADER = (
    "Deterministic scan loader: a single-page RGB uint16 TIFF is read with tifffile "
    "exactly as stored (page 0, no rotation, no ICC application, no curve) and "
    "converted to float32 linear transmittance T = uint16 / 65535.0. Any other "
    "format, bit depth, sample count or page count is rejected with a clear error, "
    "never converted."
)

REAL_NO_ANALYSIS_PROOF = (
    "Per case: the golden run's config asserts is_local_initialized (the analysed "
    "bounds are copied into local_floors/local_ceils), and "
    "analyze_log_exposure_bounds_from_log is patched to raise for the golden run "
    "only, so it aborts if any automatic bounds analysis were attempted. The "
    "preceding per-config analysis run is the sanctioned bounds source (VAL-REF-003) "
    "and uses NegPy's real analyze function on the config's unmixed meter grid."
)

REAL_PORT_INPUTS = PORT_INPUTS

REAL_CONFIGS = (
    # (suffix, config dict without local bounds; NegPy analyses the bounds)
    ("xtalk_off", lambda stock: {"crosstalk_strength": 0.0}),
    (
        "ektar_trims",
        lambda stock: dict(
            crosstalk_strength=0.6,
            white_point_offset=-0.05,
            black_point_offset=0.04,
            white_point_trim_red=0.03,
            white_point_trim_blue=-0.02,
            black_point_trim_green=0.02,
            **stock("Kodak Ektar 100 (approx)"),
        ),
    ),
)


def _load_scan(np, tifffile, path: Path):
    """The documented loader (LOADER): uint16 RGB single-page TIFF -> f32 /65535."""
    with tifffile.TiffFile(path) as tf:
        if len(tf.pages) != 1:
            raise SystemExit(
                f"{path}: {len(tf.pages)} pages; only single-page scans are supported"
            )
        page = tf.pages[0]
        if page.dtype != np.uint16:
            raise SystemExit(
                f"{path}: sample dtype {page.dtype}; only 16-bit (uint16) TIFF scans are supported"
            )
        arr = page.asarray()
    if arr.ndim != 3 or arr.shape[2] != 3:
        raise SystemExit(
            f"{path}: shape {tuple(arr.shape)}; only 3-sample RGB scans are supported"
        )
    return np.ascontiguousarray(
        arr.astype(np.float32) / np.float32(65535.0), dtype=np.float32
    )


@contextlib.contextmanager
def _no_auto_analysis(modules):
    """Patch analyze_log_exposure_bounds_from_log to raise; restore on exit."""
    saved = [(m, m.analyze_log_exposure_bounds_from_log) for m in modules]

    def forbid(*_args, **_kwargs):
        raise AssertionError(
            "automatic bounds analysis ran; the fixed-calibration golden run must never analyze"
        )

    for m, _fn in saved:
        m.analyze_log_exposure_bounds_from_log = forbid
    try:
        yield
    finally:
        for m, fn in saved:
            m.analyze_log_exposure_bounds_from_log = fn


def _floats(b):
    return [float(v) for v in b]


def _bounds_gap(a, b):
    return max(abs(x - y) for x, y in zip(a, b))


def _real_mode(args, revision, env):
    """VAL-REF-003: real-scan capture/check. See the module docstring."""
    np, tifffile = env.np, env.tifffile
    scans_dir = args.scans
    if not scans_dir.is_dir():
        raise SystemExit(
            f"{scans_dir}: no scans directory; the real-scan leg is blocked on user-supplied scans"
        )
    scan_paths = sorted(
        p for p in scans_dir.iterdir() if p.is_file() and not p.name.startswith(".")
    )
    non_tiff = [p for p in scan_paths if p.suffix.lower() not in (".tif", ".tiff")]
    if non_tiff:
        raise SystemExit(
            "unsupported scan format(s), not converting: "
            + ", ".join(f"{p.name} ({p.suffix or 'no extension'})" for p in non_tiff)
        )
    if not scan_paths:
        raise SystemExit(
            f"{scans_dir}: no TIFF scans; the real-scan leg is blocked on user-supplied scans"
        )

    def stock(profile):
        matrix = env.CrosstalkProfiles.get_matrix(profile)
        if not matrix:
            raise SystemExit(f"Bundled crosstalk profile missing: {profile}")
        return {
            "crosstalk_profile": profile,
            "crosstalk_matrix": tuple(float(v) for v in matrix),
        }

    configs = [(suffix, build(stock)) for suffix, build in REAL_CONFIGS]

    scans_meta = {}
    loaded = {}
    for path in scan_paths:
        data = path.read_bytes()
        image = _load_scan(np, tifffile, path)
        scans_meta[path.stem] = {
            "path": str(path),
            "sha256": hashlib.sha256(data).hexdigest(),
            "bytes": len(data),
            "shape": list(image.shape),
            "dtype": "uint16",
            "loader": LOADER,
        }
        loaded[path.stem] = image

    def capture_case(stem, suffix, cfg_dict):
        """One scan x config: NegPy analysis for bounds, then the fixed golden run."""
        name = f"{stem}_{suffix}"
        image = loaded[stem]
        # Analysis run: local bounds uninitialized, NegPy's real analyze function
        # on this config's unmixed meter grid (processor.py analyze_base).
        analysis_cfg = env.ProcessConfig(**cfg_dict)
        if analysis_cfg.is_local_initialized:
            raise SystemExit(
                f"{name}: analysis config must leave local bounds uninitialized"
            )
        context = env.PipelineContext(
            original_size=image.shape[:2],
            scale_factor=1.0,
            process_mode=env.ProcessMode.C41,
        )
        env.NormalizationProcessor(analysis_cfg).process(image, context)
        an_pre = _floats(context.metrics["pre_trim_bounds"].floors)
        an_pre_c = _floats(context.metrics["pre_trim_bounds"].ceils)
        an_fin = _floats(context.metrics["final_bounds"].floors)
        an_fin_c = _floats(context.metrics["final_bounds"].ceils)
        if not all(np.isfinite(an_pre + an_pre_c + an_fin + an_fin_c)):
            raise SystemExit(f"{name}: analysis produced non-finite bounds")
        if all(v == 0.0 for v in an_pre):
            raise SystemExit(
                f"{name}: analysis produced all-zero floors; NegPy would re-analyze the golden"
            )

        # Golden run: the analysed pre-trim bounds become the fixed calibration.
        config = env.ProcessConfig(
            **dict(cfg_dict, local_floors=tuple(an_pre), local_ceils=tuple(an_pre_c))
        )
        if not config.is_local_initialized:
            raise SystemExit(f"{name}: fixed config is not local-initialized")
        with _no_auto_analysis((env.processor_module, env.normalization_module)):
            context = env.PipelineContext(
                original_size=image.shape[:2],
                scale_factor=1.0,
                process_mode=env.ProcessMode.C41,
            )
            normalized = env.NormalizationProcessor(config).process(image, context)
        unmix = env.effective_crosstalk_matrix(config, context.process_mode)
        open_log = np.ascontiguousarray(env.negpy_core.log_density_open(image))
        unmixed = env.unmix_log_image(open_log, unmix)
        if unmix is None and unmixed is open_log:
            unmixed = unmixed.copy()
        pre = context.metrics["pre_trim_bounds"]
        fin = context.metrics["final_bounds"]
        # The fixed calibration must reproduce the analysed bounds after the same
        # trims (f64 vs f32 arithmetic may differ by <= 1 ulp of f32).
        for got, want in (
            (pre.floors, an_pre),
            (pre.ceils, an_pre_c),
            (fin.floors, an_fin),
            (fin.ceils, an_fin_c),
        ):
            if _bounds_gap(_floats(got), want) > 1e-6:
                raise SystemExit(
                    f"{name}: golden bounds diverge from the analysis run: {_bounds_gap(_floats(got), want)}"
                )
        record = {
            "families": ["real-scan"],
            "scan": stem,
            "config": json.loads(json.dumps(dataclasses.asdict(config))),
            "context_process_mode": str(env.ProcessMode.C41),
            "effective_crosstalk_matrix": None
            if unmix is None
            else [[float(v) for v in row] for row in np.asarray(unmix)],
            "effective_crosstalk_identity": unmix is None,
            "analysis_floors": an_pre,
            "analysis_ceils": an_pre_c,
            "analysis_final_floors": an_fin,
            "analysis_final_ceils": an_fin_c,
            "pre_trim_floors": _floats(pre.floors),
            "pre_trim_ceils": _floats(pre.ceils),
            "final_floors": _floats(fin.floors),
            "final_ceils": _floats(fin.ceils),
            "is_local_initialized": bool(config.is_local_initialized),
            "no_analysis_ran": True,
            "reaches": {},
            "arrays": {},
        }
        if suffix == "xtalk_off":
            reaches = [("strength_0_identity", unmix is None)]
        else:
            reaches = [
                ("unmix_applied", unmix is not None),
                (
                    "trims_shift_final",
                    record["final_floors"] != record["analysis_floors"],
                ),
            ]
        for label, ok in reaches:
            if not ok:
                raise SystemExit(
                    f"{name}: does not reach the intended code path: {label}"
                )
            record["reaches"][label] = True
        arrays = {
            "input": image,
            "open_log": open_log,
            "unmixed_log": unmixed,
            "normalized": normalized,
        }
        for arr_name, arr in arrays.items():
            if arr_name != "input" and not np.isfinite(arr).all():
                raise SystemExit(f"{name}: non-finite {arr_name}")
            record["arrays"][arr_name] = {
                "shape": list(arr.shape),
                "dtype": str(arr.dtype),
                "sha256": hashlib.sha256(
                    np.ascontiguousarray(arr).tobytes()
                ).hexdigest(),
            }
        return name, record, arrays

    def capture_all():
        for stem in scans_meta:
            for suffix, cfg_dict in configs:
                yield capture_case(stem, suffix, cfg_dict)

    expected_names = [
        f"{stem}_{suffix}" for stem in scans_meta for suffix, _ in configs
    ]

    if args.capture:
        destination = args.destination
        destination.mkdir(parents=True, exist_ok=True)
        records = {}
        with zipfile.ZipFile(
            destination / "goldens.npz",
            "w",
            compression=zipfile.ZIP_STORED,
            allowZip64=True,
        ) as zf:
            for name, record, arrays in capture_all():
                records[name] = record
                for arr_name in ("input", "open_log", "unmixed_log", "normalized"):
                    key = f"{name}_{arr_name}"
                    with zf.open(key + ".npy", "w", force_zip64=True) as fid:
                        np.lib.format.write_array(
                            fid, arrays[arr_name], allow_pickle=False
                        )
                    del arrays[arr_name]
        index = _real_index(revision, env, scans_meta, records)
        (destination / "index.json").write_text(json.dumps(index, indent=2) + "\n")
        capture_log = {
            "mode": "real-scans",
            "negpy_commit": revision,
            "scans": scans_meta,
            "cases": [
                {
                    "case": f"{stem}_{suffix}",
                    "scan": stem,
                    "config_name": suffix,
                    "analysis_bounds": {
                        "floors": record["analysis_floors"],
                        "ceils": record["analysis_ceils"],
                    },
                    "analysis_final_bounds": {
                        "floors": record["analysis_final_floors"],
                        "ceils": record["analysis_final_ceils"],
                    },
                    "golden_bounds": {
                        "pre_trim_floors": record["pre_trim_floors"],
                        "pre_trim_ceils": record["pre_trim_ceils"],
                        "final_floors": record["final_floors"],
                        "final_ceils": record["final_ceils"],
                    },
                    "no_analysis_ran": record["no_analysis_ran"],
                }
                for stem in scans_meta
                for suffix, _cfg in configs
                for record in (records[f"{stem}_{suffix}"],)
            ],
        }
        (destination / "capture_log.json").write_text(
            json.dumps(capture_log, indent=2) + "\n"
        )
        print(
            json.dumps(
                {"status": "captured", "scans": len(scans_meta), "cases": len(records)}
            )
        )
        return

    # --check: recompute from the scans and compare; never writes.
    stored_index = json.loads((args.destination / "index.json").read_text())
    failures = []
    for key in (
        "negpy_commit",
        "tolerance",
        "provenance",
        "no_analysis_proof",
        "port_inputs",
        "mode",
        "loader",
        "scans",
    ):
        if stored_index.get(key) != _real_index(revision, env, scans_meta, {})[key]:
            failures.append(f"index metadata differs: {key}")
    stored_cases = stored_index.get("cases", {})
    if sorted(stored_cases) != sorted(expected_names):
        failures.append(
            f"case set differs: missing {sorted(set(expected_names) - set(stored_cases))}, "
            f"extra {sorted(set(stored_cases) - set(expected_names))}"
        )
    stored = np.load(args.destination / "goldens.npz", allow_pickle=False)
    errors = {}
    for name, record, arrays in capture_all():
        stored_record = stored_cases.get(name)
        if stored_record is None:
            continue
        for key in (
            "families",
            "scan",
            "config",
            "context_process_mode",
            "effective_crosstalk_identity",
            "is_local_initialized",
            "no_analysis_ran",
            "reaches",
            "analysis_floors",
            "analysis_ceils",
            "analysis_final_floors",
            "analysis_final_ceils",
        ):
            if stored_record.get(key) != record[key]:
                failures.append(f"{name}: index field differs: {key}")
        if (
            stored_record.get("effective_crosstalk_matrix")
            != record["effective_crosstalk_matrix"]
        ):
            failures.append(f"{name}: effective crosstalk matrix differs")
        for key in ("pre_trim_floors", "pre_trim_ceils", "final_floors", "final_ceils"):
            if _bounds_gap(stored_record[key], record[key]) > 1e-9:
                failures.append(f"{name}: {key} differs")
        for arr_name in record["arrays"]:
            key = f"{name}_{arr_name}"
            fresh = arrays.pop(arr_name)
            if key not in stored:
                failures.append(f"{key}: missing from stored goldens")
                continue
            have = stored[key]
            if have.shape != fresh.shape or have.dtype != fresh.dtype:
                failures.append(
                    f"{key}: shape/dtype differs: {have.shape}/{have.dtype}"
                )
                continue
            if not np.array_equal(np.isnan(have), np.isnan(fresh)):
                failures.append(f"{key}: NaN positions differ")
            if not np.allclose(
                fresh,
                have,
                atol=TOLERANCE["abs"],
                rtol=TOLERANCE["rel"],
                equal_nan=True,
            ):
                failures.append(f"{key}: values exceed tolerance")
            with np.errstate(invalid="ignore"):
                delta = np.abs(fresh.astype(np.float64) - have)
            finite = delta[np.isfinite(delta)]
            errors[key] = {
                "max": float(finite.max()) if finite.size else 0.0,
                "p99": float(np.percentile(finite, 99)) if finite.size else 0.0,
            }
        del arrays
    if failures:
        print(json.dumps({"status": "failed", "failures": failures}, indent=2))
        raise SystemExit(1)
    worst = max((e["max"] for e in errors.values()), default=0.0)
    print(
        json.dumps(
            {
                "status": "passed",
                "scans": len(scans_meta),
                "cases": len(expected_names),
                "keys": len(errors),
                "max_error": worst,
                "errors": errors,
            }
        )
    )


def _real_index(revision, env, scans_meta, records):
    return {
        "negpy_commit": revision,
        "negpy_package": str(Path(env.negpy_file).resolve()),
        "negpy_core": str(Path(env.negpy_core_file).resolve()),
        "numpy": env.np.__version__,
        "tool": "tools/phase2/reference.py",
        "mode": "real-scans",
        "loader": LOADER,
        "scans": scans_meta,
        "tolerance": TOLERANCE,
        "provenance": {
            "input": LOADER,
            "analysis_bounds": "NegPy's own automatic bounds analysis, run once per scan x config with "
            "the config's crosstalk settings and uninitialized local bounds: processor.py analyze_base calls "
            "analyze_log_exposure_bounds_from_log on the config's unmixed, buffer-cropped, block-median "
            "prefiltered meter grid; the captured context.metrics['pre_trim_bounds'] becomes the golden "
            "config's local_floors/local_ceils (numeric values also recorded per case as analysis_floors/"
            "analysis_ceils).",
            "open_log": PROVENANCE["open_log"],
            "unmixed_log": PROVENANCE["unmixed_log"],
            "normalized": PROVENANCE["normalized"],
            "pre_trim_bounds": PROVENANCE["pre_trim_bounds"],
            "final_bounds": PROVENANCE["final_bounds"],
            "effective_crosstalk_matrix": PROVENANCE["effective_crosstalk_matrix"],
            "no_analysis": "analyze_log_exposure_bounds_from_log is patched to raise around each fixed-"
            "calibration golden run (capture and check); the per-config analysis run that derives the bounds "
            "uses NegPy's real analyze function.",
        },
        "no_analysis_proof": REAL_NO_ANALYSIS_PROOF,
        "port_inputs": REAL_PORT_INPUTS,
        "cases": records,
    }


def _pin_guard(source: Path) -> str:
    revision = subprocess.check_output(
        ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != PIN or subprocess.check_output(
        ["git", "-C", str(source), "status", "--porcelain", "--untracked-files=no"]
    ):
        raise SystemExit("Expected an unmodified pinned NegPy checkout")
    return revision


def _ramp(np, h, w, lo, hi, chroma=None):
    ramp = np.geomspace(lo, hi, w, dtype=np.float32)
    img = np.broadcast_to(ramp[None, :, None], (h, w, 3)).copy()
    if chroma is not None:
        img = img * np.asarray(chroma, dtype=np.float32)
    return np.ascontiguousarray(img, dtype=np.float32)


def _edge_presence(np, img):
    flat = img.reshape(-1)
    return {
        "zero": bool((flat == 0).any()),
        "negative": bool((flat < 0).any()),
        "tiny_1e-8": bool((flat == np.float32(1e-8)).any()),
        "one": bool((flat == 1.0).any()),
        "above_one_1.2_4.0": bool(
            (flat == np.float32(1.2)).any() and (flat == np.float32(4.0)).any()
        ),
        "nan": bool(np.isnan(flat).any()),
        "pos_inf": bool(np.isposinf(flat).any()),
        "neg_inf": bool(np.isneginf(flat).any()),
    }


def _build_cases(np, ProcessMode, CrosstalkProfiles, default_name):
    base = dict(local_floors=(-3.2, -3.1, -3.0), local_ceils=(0.0, -0.06, -0.12))
    ramp64 = _ramp(np, 64, 64, 0.001, 1.0)
    chroma64 = _ramp(np, 64, 64, 0.001, 1.0, chroma=(0.85, 0.58, 0.33))

    dense = np.empty((16, 16, 3), np.float32)
    for i, t in enumerate([1e-6, 1e-5, 3e-6, 1e-5, 2e-6, 5e-6, 1e-6, 4e-6]):
        dense[i, :, :] = t
    for j, c in enumerate(
        [
            (1.0, 0.001, 0.02),
            (0.02, 0.9, 1e-4),
            (1e-3, 0.02, 0.8),
            (0.9, 0.02, 1e-3),
            (0.001, 0.8, 0.03),
            (0.03, 1e-3, 0.85),
            (0.7, 0.9, 0.001),
            (0.001, 0.05, 0.9),
        ]
    ):
        dense[8 + j, :, :] = c

    film_base = np.empty((16, 16, 3), np.float32)
    film_base[:] = np.geomspace(0.45, 0.7, 16, dtype=np.float32)[:, None, None]
    film_base[4:12, 4:12, :] = 0.92

    near_clip = np.broadcast_to(
        np.linspace(0.99, 1.0, 16, dtype=np.float32)[:, None, None], (16, 16, 3)
    ).copy()
    near_clip[0, 0] = 1.0
    near_clip = np.ascontiguousarray(near_clip, dtype=np.float32)

    edge = np.zeros((8, 8, 3), np.float32)
    flat = edge.reshape(-1, 3)
    for i, v in enumerate(
        [0.0, -0.1, 1e-8, 1.0, 1.2, 4.0, np.nan, np.inf, -np.inf, 0.99, 1e-6, 0.5]
    ):
        flat[i, :] = v
    flat[12:, :] = np.geomspace(0.001, 1.0, len(flat) - 12, dtype=np.float32)[:, None]
    edge = np.ascontiguousarray(edge, dtype=np.float32)

    def stock(profile):
        matrix = CrosstalkProfiles.get_matrix(profile)
        if not matrix:
            raise SystemExit(f"Bundled crosstalk profile missing: {profile}")
        return dict(
            crosstalk_profile=profile, crosstalk_matrix=tuple(float(v) for v in matrix)
        )

    ektar = stock("Kodak Ektar 100 (approx)")
    pro400h = stock("Fujicolor Pro 400H (approx)")
    gold = stock("Kodak Gold 200 (approx)")
    vision3 = stock("Kodak VISION3 250D 5207/7207 (approx)")

    dmin = (0.02, -0.04, -0.08)
    dmax = (-3.4, -3.3, -3.2)

    cases = [
        {
            "name": "gray_ramp_64",
            "families": ["1-gray-ramp", "5-64x64"],
            "image": ramp64,
            "config": dict(base),
        },
        {
            "name": "chromatic_ramp_64",
            "families": ["1-chromatic-ramp"],
            "image": chroma64,
            "config": dict(base),
        },
        {
            "name": "dense_saturated",
            "families": ["2-dense-saturated"],
            "image": dense,
            "config": dict(base),
            "expect": [
                ("dense_le_1e-5", lambda r: float(r["input"].min()) <= 1e-5),
                ("dense_below_zero", lambda r: float(r["normalized"].min()) < 0.0),
            ],
        },
        {
            "name": "film_base_patch",
            "families": ["3-film-base-patch"],
            "image": film_base,
            "config": dict(base),
            "expect": [
                (
                    "film_base_uniform",
                    lambda r: float(np.ptp(r["input"][4:12, 4:12])) == 0.0,
                ),
                (
                    "film_base_high_T",
                    lambda r: float(r["input"][4:12, 4:12].min()) > 0.9,
                ),
            ],
        },
        {
            "name": "near_clip",
            "families": ["3-near-clip"],
            "image": near_clip,
            "config": dict(base),
            "expect": [
                (
                    "near_clip_range",
                    lambda r: (
                        float(r["input"].min()) >= 0.99
                        and float(r["input"].max()) <= 1.0
                    ),
                ),
            ],
        },
        {
            "name": "edge_values",
            "families": ["4-edge-values"],
            "image": edge,
            "config": dict(base),
            "expect": [
                (f"edge_{k}", (lambda v: lambda r: bool(v))(v))
                for k, v in _edge_presence(np, edge).items()
            ],
        },
        {
            "name": "size_1x1",
            "families": ["5-small-sizes"],
            "image": np.full((1, 1, 3), 0.5, np.float32),
            "config": dict(base),
        },
        {
            "name": "size_1x7",
            "families": ["5-small-sizes"],
            "image": _ramp(np, 1, 7, 0.01, 0.9),
            "config": dict(base),
        },
        {
            "name": "size_13x5",
            "families": ["5-small-sizes"],
            "image": _ramp(np, 13, 5, 0.005, 0.95),
            "config": dict(base),
        },
        {
            "name": "manual_dmin_only",
            "families": ["6-manual-dmin-only"],
            "image": ramp64,
            "config": dict(base, manual_dmin=dmin),
            "expect": [
                (
                    "manual_dmin_replaces_ceils",
                    lambda r: tuple(r["fin_ceils"]) == tuple(float(v) for v in dmin),
                ),
                (
                    "floors_from_local",
                    lambda r: tuple(r["fin_floors"]) == tuple(base["local_floors"]),
                ),
            ],
        },
        {
            "name": "manual_dmax_only",
            "families": ["6-manual-dmax-only"],
            "image": ramp64,
            "config": dict(base, manual_dmax=dmax),
            "expect": [
                (
                    "manual_dmax_replaces_floors",
                    lambda r: tuple(r["fin_floors"]) == tuple(float(v) for v in dmax),
                ),
                (
                    "ceils_from_local",
                    lambda r: tuple(r["fin_ceils"]) == tuple(base["local_ceils"]),
                ),
            ],
        },
        {
            "name": "point_offsets_trims",
            "families": ["7-point-offsets-trims"],
            "image": chroma64,
            "config": dict(
                base,
                white_point_offset=-0.05,
                black_point_offset=0.04,
                white_point_trim_red=0.03,
                white_point_trim_blue=-0.02,
                black_point_trim_green=0.02,
            ),
            "expect": [
                ("trims_shift_floors", lambda r: r["fin_floors"] != r["pre_floors"]),
                ("trims_shift_ceils", lambda r: r["fin_ceils"] != r["pre_ceils"]),
            ],
        },
        {
            "name": "crosstalk_generic_s0",
            "families": ["8-strength-0", "8-generic-c41"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=0.0),
            "expect": [("strength_0_identity", lambda r: r["unmix"] is None)],
        },
        {
            "name": "crosstalk_generic_s05",
            "families": ["8-strength-partial", "8-generic-c41"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=0.5),
            "expect": [("unmix_applied", lambda r: r["unmix"] is not None)],
        },
        {
            "name": "crosstalk_generic_s1",
            "families": ["8-strength-1", "8-generic-c41"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=1.0),
            "expect": [("unmix_applied", lambda r: r["unmix"] is not None)],
        },
        {
            "name": "crosstalk_ektar_s0",
            "families": ["8-strength-0", "8-stock-profiles"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=0.0, **ektar),
            "expect": [("strength_0_identity", lambda r: r["unmix"] is None)],
        },
        {
            "name": "crosstalk_ektar_s1",
            "families": ["8-strength-1", "8-stock-profiles"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=1.0, **ektar),
            "expect": [
                ("unmix_applied", lambda r: r["unmix"] is not None),
                (
                    "stock_matrix_baked",
                    lambda r: r["config"]["crosstalk_matrix"] is not None,
                ),
            ],
        },
        {
            "name": "crosstalk_pro400h_s06",
            "families": ["8-strength-partial", "8-stock-profiles"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=0.6, **pro400h),
            "expect": [("unmix_applied", lambda r: r["unmix"] is not None)],
        },
        {
            "name": "crosstalk_gold_s03",
            "families": ["8-strength-partial", "8-stock-profiles"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=0.35, **gold),
            "expect": [("unmix_applied", lambda r: r["unmix"] is not None)],
        },
        {
            "name": "crosstalk_vision3_s1",
            "families": ["8-strength-1", "8-stock-profiles"],
            "image": ramp64,
            "config": dict(base, crosstalk_strength=1.0, **vision3),
            "expect": [("unmix_applied", lambda r: r["unmix"] is not None)],
        },
        {
            "name": "bw_stock_c41_s1",
            "families": ["8b-bw-stock-c41-strength"],
            "image": ramp64,
            # process_mode is set directly: with_process_mode would zero the local bounds and
            # trigger auto-analysis (process/models.py with_process_mode -> invalidate_local_bounds).
            "config": dict(
                base, process_mode=ProcessMode.BW, crosstalk_strength=1.0, **ektar
            ),
            "mode": ProcessMode.BW,
            "expect": [
                ("bw_gated_identity", lambda r: r["unmix"] is None),
                (
                    "strength_positive",
                    lambda r: float(r["config"]["crosstalk_strength"]) > 0.0,
                ),
                ("mode_bw", lambda r: r["config"]["process_mode"] == "B&W Negative"),
            ],
        },
        {
            "name": "bw_crosstalk_off",
            "families": ["8b-bw-crosstalk-off"],
            "image": ramp64,
            "config": dict(base, process_mode=ProcessMode.BW),
            "mode": ProcessMode.BW,
            "expect": [("bw_gated_identity", lambda r: r["unmix"] is None)],
        },
        {
            "name": "span_tiny",
            "families": ["9-span-tiny"],
            "image": ramp64,
            "config": dict(local_floors=(0.5, 0.5, 0.5), local_ceils=(0.5 + 6e-7,) * 3),
            "expect": [
                (
                    "span_below_1e-6_f32",
                    lambda r: (
                        abs(
                            float(np.float32(r["fin_ceils"][0]))
                            - float(np.float32(r["fin_floors"][0]))
                        )
                        < 1e-6
                    ),
                ),
                (
                    "guard_denominator_used",
                    lambda r: abs(float(r["normalized"].min())) > 1e3,
                ),
            ],
        },
        {
            "name": "span_zero",
            "families": ["9-span-zero"],
            "image": ramp64,
            "config": dict(local_floors=(0.7, 0.7, 0.7), local_ceils=(0.7, 0.7, 0.7)),
            "expect": [
                (
                    "span_exactly_zero",
                    lambda r: r["fin_ceils"][0] == r["fin_floors"][0],
                ),
                (
                    "guard_denominator_used",
                    lambda r: abs(float(r["normalized"].min())) > 1e3,
                ),
            ],
        },
        {
            "name": "beyond_unit",
            "families": ["10-beyond-unit"],
            "image": np.array([[[1e-6, 4.0, 0.5], [2.0, 1e-6, 0.5]]], np.float32),
            "config": dict(
                local_floors=(-2.0, -2.0, -2.0), local_ceils=(0.0, 0.0, 0.0)
            ),
            "expect": [
                ("normalized_above_1", lambda r: float(r["normalized"].max()) > 1.0),
                ("normalized_below_0", lambda r: float(r["normalized"].min()) < 0.0),
            ],
        },
    ]
    for case in cases:
        case.setdefault("mode", ProcessMode.C41)
        case.setdefault("expect", [])
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source", type=Path, help="pinned NegPy checkout")
    parser.add_argument("destination", type=Path, help="golden fixture directory")
    parser.add_argument(
        "--scans",
        type=Path,
        default=None,
        help="real-scan mode: directory of user-supplied scans",
    )
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument(
        "--capture", action="store_true", help="capture goldens (writes files)"
    )
    group.add_argument(
        "--check", action="store_true", help="recompute and compare; never writes"
    )
    args = parser.parse_args()

    source = args.source.resolve()
    revision = _pin_guard(source)

    sys.path.insert(0, str(source))
    import numpy as np
    import negpy
    import negpy_core

    if Path(negpy.__file__).resolve() != (source / "negpy" / "__init__.py").resolve():
        raise SystemExit(
            f"negpy imports from {negpy.__file__}, not the pinned checkout"
        )

    from negpy.domain.interfaces import PipelineContext
    from negpy.domain.migrations import CROSSTALK_PROFILE_RENAMES
    from negpy.features.exposure.normalization import (
        effective_crosstalk_matrix,
        unmix_log_image,
    )
    from negpy.features.exposure.processor import NormalizationProcessor
    import negpy.features.exposure.processor as processor_module
    import negpy.features.exposure.normalization as normalization_module
    from negpy.features.process.models import (
        DEFAULT_CROSSTALK_MATRIX,
        ProcessConfig,
        ProcessMode,
    )
    from negpy.services.assets.crosstalk import DEFAULT_NAME, CrosstalkProfiles

    if args.scans is not None:
        import tifffile

        _real_mode(
            args,
            revision,
            SimpleNamespace(
                np=np,
                tifffile=tifffile,
                negpy_core=negpy_core,
                negpy_file=negpy.__file__,
                negpy_core_file=negpy_core.__file__,
                PipelineContext=PipelineContext,
                ProcessConfig=ProcessConfig,
                ProcessMode=ProcessMode,
                NormalizationProcessor=NormalizationProcessor,
                effective_crosstalk_matrix=effective_crosstalk_matrix,
                unmix_log_image=unmix_log_image,
                processor_module=processor_module,
                normalization_module=normalization_module,
                CrosstalkProfiles=CrosstalkProfiles,
            ),
        )
        return

    def forbid_auto_analysis(*_args, **_kwargs):
        raise AssertionError(
            "automatic bounds analysis ran; fixed-calibration goldens must never analyze"
        )

    processor_module.analyze_log_exposure_bounds_from_log = forbid_auto_analysis
    normalization_module.analyze_log_exposure_bounds_from_log = forbid_auto_analysis

    cases = _build_cases(np, ProcessMode, CrosstalkProfiles, DEFAULT_NAME)

    records = {}
    arrays = {}
    for case in cases:
        config = ProcessConfig(**case["config"])
        if not config.is_local_initialized:
            raise SystemExit(
                f"{case['name']}: local_floors all zero; NegPy would auto-analyze"
            )
        image = np.ascontiguousarray(case["image"], dtype=np.float32)
        context = PipelineContext(
            original_size=image.shape[:2], scale_factor=1.0, process_mode=case["mode"]
        )
        normalized = NormalizationProcessor(config).process(image, context)
        unmix = effective_crosstalk_matrix(config, context.process_mode)
        open_log = negpy_core.log_density_open(image)
        unmixed = unmix_log_image(open_log, unmix)
        identity_unmix = unmix is None
        if identity_unmix and unmixed is open_log:
            unmixed = unmixed.copy()
        pre = context.metrics["pre_trim_bounds"]
        fin = context.metrics["final_bounds"]
        record = {
            "families": case["families"],
            "config": json.loads(json.dumps(dataclasses.asdict(config))),
            "context_process_mode": str(case["mode"]),
            "effective_crosstalk_matrix": None
            if unmix is None
            else [[float(v) for v in row] for row in np.asarray(unmix)],
            "effective_crosstalk_identity": identity_unmix,
            "pre_trim_floors": [float(v) for v in pre.floors],
            "pre_trim_ceils": [float(v) for v in pre.ceils],
            "final_floors": [float(v) for v in fin.floors],
            "final_ceils": [float(v) for v in fin.ceils],
            "is_local_initialized": bool(config.is_local_initialized),
            "no_analysis_ran": True,
            "reaches": {},
            "arrays": {},
        }
        for name, arr in (
            ("input", image),
            ("open_log", open_log),
            ("unmixed_log", unmixed),
            ("normalized", normalized),
        ):
            if name != "input" and not np.isfinite(arr).all():
                raise SystemExit(f"{case['name']}: non-finite {name}")
            record["arrays"][name] = {
                "shape": list(arr.shape),
                "dtype": str(arr.dtype),
                "sha256": hashlib.sha256(
                    np.ascontiguousarray(arr).tobytes()
                ).hexdigest(),
            }
            arrays[f"{case['name']}_{name}"] = arr
        rec = {
            "input": image,
            "normalized": normalized,
            "unmix": unmix,
            "pre_floors": record["pre_trim_floors"],
            "pre_ceils": record["pre_trim_ceils"],
            "fin_floors": record["final_floors"],
            "fin_ceils": record["final_ceils"],
            "config": record["config"],
        }
        for label, ok in case["expect"]:
            if not ok(rec):
                raise SystemExit(
                    f"{case['name']}: does not reach the intended code path: {label}"
                )
            record["reaches"][label] = True
        records[case["name"]] = record

    crosstalk_data = {
        "negpy_commit": revision,
        "default_name": DEFAULT_NAME,
        "default_matrix": [float(v) for v in DEFAULT_CROSSTALK_MATRIX],
        "default_note": "Generic C41 has no TOML file; CrosstalkProfiles.get_matrix returns None and "
        "the render resolves to default_matrix (negpy/features/process/models.py)",
        "renames": dict(CROSSTALK_PROFILE_RENAMES),
        "profiles": {
            name: {
                "type": CrosstalkProfiles.get_type(name),
                "process": CrosstalkProfiles.get_process(name),
                "matrix": [float(v) for v in matrix],
            }
            for name, matrix in CrosstalkProfiles.scan_bundled().items()
        },
    }

    index = {
        "negpy_commit": revision,
        "negpy_package": str(Path(negpy.__file__).resolve()),
        "negpy_core": str(Path(negpy_core.__file__).resolve()),
        "numpy": np.__version__,
        "tool": "tools/phase2/reference.py",
        "tolerance": TOLERANCE,
        "provenance": PROVENANCE,
        "no_analysis_proof": NO_ANALYSIS_PROOF,
        "port_inputs": PORT_INPUTS,
        "cases": records,
    }

    if args.capture:
        destination = args.destination
        destination.mkdir(parents=True, exist_ok=True)
        np.savez_compressed(destination / "goldens.npz", **arrays)
        (destination / "index.json").write_text(json.dumps(index, indent=2) + "\n")
        (destination / "crosstalk.json").write_text(
            json.dumps(crosstalk_data, indent=2) + "\n"
        )
        sizes = {
            p.name: p.stat().st_size
            for p in (
                destination / "goldens.npz",
                destination / "index.json",
                destination / "crosstalk.json",
            )
        }
        print(
            json.dumps(
                {
                    "status": "captured",
                    "cases": len(cases),
                    "arrays": len(arrays),
                    "sizes": sizes,
                }
            )
        )
        return

    # --check: recompute and compare; never writes.
    failures = []
    errors = {}
    stored_index = json.loads((args.destination / "index.json").read_text())
    stored_crosstalk = json.loads((args.destination / "crosstalk.json").read_text())
    if stored_crosstalk != crosstalk_data:
        failures.append(
            "crosstalk.json differs from the recomputed bundled-profile data"
        )
    for key in (
        "negpy_commit",
        "tolerance",
        "provenance",
        "no_analysis_proof",
        "port_inputs",
    ):
        if stored_index.get(key) != index[key]:
            failures.append(f"index metadata differs: {key}")
    stored = np.load(args.destination / "goldens.npz", allow_pickle=False)
    if set(stored.files) != set(arrays):
        failures.append(
            f"goldens keys differ: missing {sorted(set(arrays) - set(stored.files))}, "
            f"extra {sorted(set(stored.files) - set(arrays))}"
        )

    def max_err(a, b):
        a = np.asarray(a, dtype=np.float64)
        b = np.asarray(b, dtype=np.float64)
        if a.shape != b.shape:
            return float("inf")
        both_nan = np.isnan(a) & np.isnan(b)
        a = np.where(both_nan, 0.0, a)
        b = np.where(both_nan, 0.0, b)
        delta = np.abs(a - b)
        denom = np.maximum(np.abs(a), np.abs(b))
        ok = (delta <= TOLERANCE["abs"]) | (
            delta / np.maximum(denom, 1e-300) <= TOLERANCE["rel"]
        )
        return 0.0 if bool(ok.all()) else float(delta[~ok].max())

    for case in cases:
        name = case["name"]
        record = records[name]
        stored_record = stored_index["cases"].get(name)
        if stored_record is None:
            failures.append(f"{name}: missing from index.json")
            continue
        for key in (
            "families",
            "config",
            "context_process_mode",
            "effective_crosstalk_identity",
            "is_local_initialized",
            "no_analysis_ran",
            "reaches",
        ):
            if stored_record.get(key) != record[key]:
                failures.append(f"{name}: index field differs: {key}")
        if (
            stored_record.get("effective_crosstalk_matrix")
            != record["effective_crosstalk_matrix"]
        ):
            failures.append(f"{name}: effective crosstalk matrix differs")
        for key in ("pre_trim_floors", "pre_trim_ceils", "final_floors", "final_ceils"):
            err = max_err(stored_record[key], record[key])
            if err:
                failures.append(f"{name}: {key} differs (max error {err})")
        for arr_name, meta in record["arrays"].items():
            key = f"{name}_{arr_name}"
            if key not in stored:
                continue
            fresh = arrays[key]
            have = stored[key]
            if have.shape != fresh.shape or have.dtype != fresh.dtype:
                failures.append(
                    f"{key}: shape/dtype differs: {have.shape}/{have.dtype}"
                )
                continue
            if not np.array_equal(np.isnan(have), np.isnan(fresh)):
                failures.append(f"{key}: NaN positions differ")
            if not np.allclose(
                fresh,
                have,
                atol=TOLERANCE["abs"],
                rtol=TOLERANCE["rel"],
                equal_nan=True,
            ):
                failures.append(f"{key}: values exceed tolerance")
            with np.errstate(
                invalid="ignore"
            ):  # +inf entries: inf - inf is NaN, positions already compared
                delta = np.abs(fresh.astype(np.float64) - have)
            finite = delta[np.isfinite(delta)]
            errors[key] = {
                "max": float(finite.max()) if finite.size else 0.0,
                "p99": float(np.percentile(finite, 99)) if finite.size else 0.0,
            }

    if failures:
        print(json.dumps({"status": "failed", "failures": failures}, indent=2))
        raise SystemExit(1)
    worst = max((e["max"] for e in errors.values()), default=0.0)
    print(
        json.dumps(
            {
                "status": "passed",
                "cases": len(cases),
                "keys": len(errors),
                "max_error": worst,
                "errors": errors,
            }
        )
    )


if __name__ == "__main__":
    main()
