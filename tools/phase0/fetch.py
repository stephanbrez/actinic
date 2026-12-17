"""Fetch exact audited sources into ignored cache/phase0; refuse existing dirty trees."""

import json
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[2]
for name, pin in json.loads(
    (root / "docs/phase0/sources.lock.json").read_text()
).items():
    dest = root / "cache/phase0" / name
    if not dest.exists():
        dest.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["git", "clone", pin["url"], str(dest)], check=True)
    if subprocess.check_output(
        ["git", "-C", str(dest), "status", "--porcelain", "--untracked-files=no"]
    ):
        raise SystemExit(f"Dirty checkout: {dest}")
    subprocess.run(
        ["git", "-C", str(dest), "checkout", "--detach", pin["commit"]], check=True
    )
