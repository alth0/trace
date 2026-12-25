"""Compatibility entry point for tools_mt07_telmod/maintenance/doxygen_math.py."""

from pathlib import Path
import runpy


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    runpy.run_path(str(root / "tools_mt07_telmod/maintenance/doxygen_math.py"), run_name="__main__")
