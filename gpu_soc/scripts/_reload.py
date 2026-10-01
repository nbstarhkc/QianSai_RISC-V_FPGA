"""Reload the already-built DDR image and launch it, without reprogramming the FPGA.

launch_app runs on import, so it must be imported only after the DDR write has
finished; importing both up front would boot the previous image and then
overwrite it underneath the running CPU.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))

import load_ddr_robust  # noqa: E402

rc = load_ddr_robust.main()
if rc:
    sys.exit(rc)

import launch_app  # noqa: E402,F401  (runs the trampoline + resume)
