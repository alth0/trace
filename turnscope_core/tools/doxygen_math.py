"""Compatibility entry point for turnscope_tools/maintenance/doxygen_math.py."""

from pathlib import Path
import runpy


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    runpy.run_path(str(root / "turnscope_tools/maintenance/doxygen_math.py"), run_name="__main__")
