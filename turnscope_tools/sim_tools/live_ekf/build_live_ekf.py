"""Build the standalone Windows live EKF simulator with MinGW-w64 GCC."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile


if not getattr(sys, "frozen", False):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from host.runtime import compile_native


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"),
                        help="MinGW-w64 GCC executable (default: CC or gcc)")
    parser.add_argument("--output", type=Path, default=Path(__file__).with_name("dist") / "turnscope-live-ekf.exe",
                        help="Output executable path")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("this build script targets Windows")
    output = args.output.resolve()
    try:
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output.parent) as temp:
            binary = Path(temp) / output.name
            compile_native("live_ekf", args.cc, binary)
            binary.replace(output)
    except (OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Live EKF build failed: {error}\n")
    print(output)


if __name__ == "__main__":
    main()
