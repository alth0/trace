"""Build the native lean EKF simulator and plot a GPS-outage comparison."""

import argparse
import csv
import math
import os
from pathlib import Path
import subprocess

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


PROJECT = Path(__file__).resolve().parents[1]
DURATION_S = 36


def run_scenario(executable, path, *outage):
    with path.open("wb") as stream:
        subprocess.run([str(executable), *map(str, outage)], stdout=stream, check=True)
    with path.open(newline="", encoding="utf-8") as stream:
        return list(csv.DictReader(stream))


def values(rows, key):
    return [float(row[key]) if row[key] else math.nan for row in rows]


def plot_comparison(continuous, outage, start, end, path):
    time = values(continuous, "time_s")
    fig, (angles, errors) = plt.subplots(2, 1, sharex=True, figsize=(10, 6), layout="constrained")
    fig.suptitle("MT-07 lean EKF simulation", fontweight="bold")
    angles.plot(time, values(continuous, "truth_roll_deg"), color="#22252b",
                linewidth=2.2, label="Simulated truth")
    for rows, label, color, style in (
        (continuous, "EKF with continuous GPS", "#007c91", "--"),
        (outage, "EKF with GPS dropout", "#9d3e1a", "-."),
    ):
        angles.plot(time, values(rows, "estimate_roll_deg"), color=color,
                    linestyle=style, label=label)
        errors.plot(time, values(rows, "error_deg"), color=color, linestyle=style)
    for axis in (angles, errors):
        outage_label = f"GPS outage ({start:g}–{end:g} s)" if axis is angles else None
        axis.axvspan(start, end, facecolor="#e8a848", alpha=0.16, zorder=-1, label=outage_label)
        axis.axhline(0, color="#6d737e", linewidth=0.6)
        axis.grid(alpha=0.2)
    angles.set_ylabel("Lean (degrees)")
    errors.set(xlabel="Time (s)", ylabel="Estimate error (degrees)")
    angles.legend(loc="upper right", fontsize=9)
    fig.savefig(path, dpi=160)
    plt.close(fig)


def report_error(rows, start, end, label):
    errors = [float(row["error_deg"]) for row in rows
              if row["error_deg"] and start <= float(row["time_s"]) < end]
    if errors:
        rmse = math.sqrt(sum(err * err for err in errors) / len(errors))
        print(f"{label} during {start:g}–{end:g} s: RMSE {rmse:.2f}°, "
              f"max |error| {max(map(abs, errors)):.2f}°")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"),
                        help="Native GCC-compatible compiler executable")
    parser.add_argument("--outage-start", type=float, default=10.0, help="Outage start in seconds")
    parser.add_argument("--outage-end", type=float, default=21.0, help="Outage end in seconds")
    args = parser.parse_args()
    if not 0 <= args.outage_start < args.outage_end <= DURATION_S:
        parser.error(f"outage must be an increasing interval within 0–{DURATION_S} seconds")

    output = PROJECT / "build-sim"
    output.mkdir(exist_ok=True)
    executable = output / ("simulate_lean_ekf.exe" if os.name == "nt" else "simulate_lean_ekf")
    try:
        subprocess.run(
            [args.cc, "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-I", "main",
             "main/lean_ekf.c", "tools/simulate_lean_ekf.c", "-lm", "-o", str(executable)],
            cwd=PROJECT, check=True,
        )
    except FileNotFoundError as error:
        parser.exit(1, f"Native compiler unavailable: {error}. Set --cc to its path.\n")

    continuous = run_scenario(executable, output / "continuous.csv")
    outage = run_scenario(executable, output / "dropout.csv", args.outage_start, args.outage_end)
    plot_comparison(continuous, outage, args.outage_start, args.outage_end, output / "lean_ekf.png")
    report_error(continuous, args.outage_start, args.outage_end, "Continuous GPS")
    report_error(outage, args.outage_start, args.outage_end, "GPS dropout")
    print(f"Plot and CSV files: {output}")


if __name__ == "__main__":
    main()
