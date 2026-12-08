"""Build the standalone Windows live EKF simulator with MinGW-w64 GCC."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


PROJECT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"),
                        help="MinGW-w64 GCC executable (default: CC or gcc)")
    parser.add_argument("--output", type=Path, default=PROJECT / "build-sim" / "live_ekf.exe",
                        help="Output executable path")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("this build script targets Windows")
    compiler = shutil.which(args.cc)
    if compiler is None:
        parser.error("MinGW-w64 GCC was not found. Set --cc to its executable path.")
    compiler = Path(compiler).resolve()
    env = os.environ.copy()
    env["PATH"] = str(compiler.parent) + os.pathsep + env["PATH"]
    output = args.output.resolve()
    try:
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output.parent) as temp:
            binary = Path(temp) / output.name
            subprocess.run(
                [str(compiler), "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-municode", "-mwindows", "-static", "-static-libgcc",
                 "-I", "main", "-I", "../components/bmi270_imu/include",
                 "tools/live_ekf.c", "tools/live_ekf_sim.c", "main/lean_ekf.c",
                 "-lcomctl32", "-lgdi32", "-lwinmm", "-lm", "-o", str(binary)],
                cwd=PROJECT, env=env, check=True,
            )
            binary.replace(output)
    except (OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Live EKF build failed: {error}\n")
    print(output)


if __name__ == "__main__":
    main()
