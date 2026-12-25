"""Compatibility entry point for the relocated host tool."""

from pathlib import Path
import runpy


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    runpy.run_path(str(root / "tools_mt07_telmod/sim_tools/live_ekf/build_live_ekf.py"), run_name="__main__")
