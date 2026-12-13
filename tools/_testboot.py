"""Shared test bootstrap for the test_*.py files in this directory.

Puts apps/ue/Tools and the local-runtime package directories on sys.path.
Replaces the per-file sys.path prologues (run-python-tests.py sets the same
paths before discovery; importing this is idempotent and also makes a test
file runnable standalone as `python tools/test_x.py`).
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
for _p in (ROOT / 'apps/ue/Tools', ROOT / 'local-runtime/triposr_packages',
           ROOT / 'local-runtime/python_packages', ROOT / 'tools'):
    if str(_p) not in sys.path:
        sys.path.insert(0, str(_p))
