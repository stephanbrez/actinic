# Pinned Nikon CML4 runtime bundle

This directory contains every fixed binary input required by
`invert_c41.py --nikon-cms`:

- twelve 65,536-entry input/output LUT planes grouped into four files;
- two padded 32x32x32 RGB CLUTs;
- the three Lab/Lch helper tables;
- Nikon's fixed LS-5000 Stage-1 composition LUT;
- the exact 12-event zero-mismatch validation receipt;
- the 492-byte Nikon Adobe RGB output profile embedded in exact TIFFs; and
- `lab-events/` — the twelve captured validation event pairs plus their
  `SHA256SUMS`, so `python nikon_cml4_oracle.py` can reproduce the
  zero-mismatch receipt from this repository alone.

`nikon_cml4.py` pins the expected byte size and SHA-256 of every runtime file.
It also pins `nikon_cml4_oracle.py` itself. Files are opened as regular,
non-symlink files, checked for replacement during the read, and rejected before
evaluation if any identity, size, hash, layout, receipt-schema, or ICC-header
check fails.

The validation receipt records:

- Stage 1: 0 mismatches / 132,720 u16 values;
- Stage 2: 0 mismatches / 132,720 u16 values; and
- all twelve padded payloads: 0 mismatches / 698,880 bytes.

The vendor DLL, VM, and scanner are not runtime dependencies and are not
included. The captured event buffers under `lab-events/` are bundled for
validation replay only and are not runtime dependencies either. The only
remaining per-frame input is the three acquisition-bound builder LUTs supplied
with `--builder`.

The Nikon Adobe RGB profile retains its embedded Nikon copyright notice. This
project is independent of and not endorsed by Nikon.
