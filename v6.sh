#!/bin/bash
cd /home/stephan/.local/src/orca/workspaces/actinic/build-phase-2
PY=cache/phase0/negpy/.venv/bin/python
{
echo "== ruff format"
uvx ruff format tools/phase2/reference.py
echo "== ruff check (my-lines only expected clean; pre-existing findings listed)"
uvx ruff check tools/phase2/reference.py 2>&1 | grep -E "^tools" | sort | uniq -c | sort -rn | head
echo "== py_compile"
$PY -m py_compile tools/phase2/reference.py && echo compile-ok
echo "== synthetic --check"
NEGPY_USER_DIR=/tmp/negpy-user-real $PY tools/phase2/reference.py cache/phase0/negpy fixtures/phase2 --check > /tmp/syn2.json
echo "syn-exit=$?"
head -c 120 /tmp/syn2.json; echo
echo "== real --check"
NEGPY_USER_DIR=/tmp/negpy-user-real $PY tools/phase2/reference.py cache/phase0/negpy cache/phase2-real-goldens --check --scans cache/phase2-scans > /tmp/real2.json
echo "real-exit=$?"
head -c 160 /tmp/real2.json; echo
} > v6.log 2>&1
echo done >> v6.log
