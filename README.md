# Actinic

A node-based digital darkroom: photographic negative development for DaVinci Resolve, powered by NegPy.

This repository contains the [Phase 0 source audit and reference harness](docs/phase0/README.md), the completed [Phase 1 OFX host feasibility spike](docs/phase1/README.md) — a minimal CPU-only OpenFX plugin, built and validated on DaVinci Resolve Studio 21.2.2 (Linux x86_64) — and the implemented [Phase 2 core negative conversion OFX](docs/phase2/README.md): **Actinic Develop** (`org.actinic.Develop`) reproduces pinned NegPy's normalization stage (pin `95003af`) with offline bit-exact parity on synthetic and real scans, host-validated on DaVinci Resolve Studio 21.2.2 (Linux x86_64). Render scale ≠ 1 is proven offline only, and host runs use GUI mode on this host; the Phase 2 README documents build, install, host instructions and the full limitations list.

All three Phase 1 exit gates — calibration file import, persistent snapshot, and full-image analysis access — are verified with evidence, and host behaviour is characterized in the Phase 1 findings.

[Development plan](docs/actinic-development-plan-v5.md)
