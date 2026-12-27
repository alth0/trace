"""Build the native lean EKF simulator and plot nominal and stress scenarios."""

import argparse
import csv
import math
import os
from pathlib import Path
import subprocess
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


if not getattr(sys, "frozen", False):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from host.runtime import configure_console, native_engine
DURATION_S = 36
TRANSITION_RATE_DEG_S = 1.0
GPS_AIDED = "3"
STRESS_TITLE = "Real-World MT-07 Stress Test"
STRESS_SERIES = (
    ("tared_roll_deg", "With measured tare", "#007c91", "-"),
    ("untared_roll_deg", "Without tare", "#9d3e1a", "--"),
)


def read_scenario(path):
    with path.open(newline="", encoding="utf-8") as stream:
        return list(csv.DictReader(stream))


def run_scenario(executable, path, *outage):
    with path.open("wb") as stream:
        subprocess.run([str(executable), *map(str, outage)], stdout=stream, check=True)
    return read_scenario(path)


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


def flagged_intervals(rows, key):
    start = None
    for row in rows:
        time = float(row["time_s"])
        if row[key] == "1":
            if start is None:
                start = time
        elif start is not None:
            yield start, time
            start = None
    if start is not None:
        yield start, float(rows[-1]["time_s"])


def plot_stress(rows, path):
    time = values(rows, "time_s")
    truth = values(rows, "truth_roll_deg")
    fig, (angles, dynamics, errors) = plt.subplots(
        3, 1, sharex=True, figsize=(11, 8), layout="constrained")
    fig.suptitle(STRESS_TITLE, fontweight="bold")
    angles.plot(time, truth, color="#22252b", linewidth=2.1, label="True roll")
    for key, label, color, style in STRESS_SERIES:
        estimate = values(rows, key)
        angles.plot(time, estimate, color=color, linestyle=style, label=label)
        errors.plot(time, [roll - reference for roll, reference in zip(estimate, truth)],
                    color=color, linestyle=style, label=label)

    speed_line, = dynamics.plot(time, [speed * 3.6 for speed in values(rows, "speed_m_s")],
                                color="#2357a3", label="Speed")
    acceleration = dynamics.twinx()
    accel_line, = acceleration.plot(time, values(rows, "longitudinal_m_s2"),
                                    color="#803a7b", label="Longitudinal acceleration")
    dynamics.set_ylabel("Speed (km/h)", color=speed_line.get_color())
    acceleration.set_ylabel("Acceleration (m/s²)", color=accel_line.get_color())
    dynamics.legend(handles=[speed_line, accel_line], loc="upper left")
    brake_ranges = list(flagged_intervals(rows, "brake_turn_in"))
    bump_ranges = list(flagged_intervals(rows, "road_bump"))
    for axis in (angles, dynamics, errors):
        for index, (start, end) in enumerate(brake_ranges):
            label = "Braking and turn-in" if axis is angles and index == 0 else None
            axis.axvspan(start, end, facecolor="#e8a848", alpha=0.16, zorder=-1, label=label)
        for index, (start, end) in enumerate(bump_ranges):
            label = "Road bump" if axis is angles and index == 0 else None
            axis.axvline((start + end) / 2, color="#687281", linestyle=":", linewidth=1.3, label=label)
        axis.grid(alpha=0.20)
    errors.axhline(0, color="#687281", linewidth=0.8)
    angles.set_ylabel("Roll (degrees)")
    angles.legend(loc="upper left", ncol=2)
    errors.set(xlabel="Time (s)", ylabel="Roll error (degrees)")
    fig.savefig(path, dpi=160)
    plt.close(fig)


def rms(errors):
    return math.sqrt(sum(error * error for error in errors) / len(errors))


def report_metrics(rows, start, end, label, reentry_after=0):
    samples = [(float(row["time_s"]), float(row["truth_roll_deg"]),
                float(row["estimate_roll_deg"]), float(row["error_deg"]), row["aiding"])
               for row in rows if row["error_deg"]]
    transitions = []
    reentries = []
    for previous, current in zip(samples, samples[1:]):
        previous_time, previous_truth, previous_roll, previous_error, previous_aiding = previous
        time, truth, roll, error, aiding = current
        if abs(truth - previous_truth) >= TRANSITION_RATE_DEG_S * (time - previous_time):
            transitions.append(abs(error))
        if time >= reentry_after and previous_aiding != GPS_AIDED and aiding == GPS_AIDED:
            reentries.append((abs(error - previous_error), abs(roll - previous_roll), time))

    all_errors = [sample[3] for sample in samples]
    outage_errors = [sample[3] for sample in samples if start <= sample[0] < end]
    print(label)
    if all_errors:
        print(f"  Full-run RMSE {rms(all_errors):.3f}°")
    if outage_errors:
        print(f"  {start:g}–{end:g} s RMSE {rms(outage_errors):.3f}°, "
              f"max |error| {max(map(abs, outage_errors)):.3f}°")
    if transitions:
        print(f"  Transition peak |error| {max(transitions):.3f}° "
              f"at truth roll rates ≥{TRANSITION_RATE_DEG_S:g}°/s")
    if reentries:
        if reentry_after > 0:
            excess, raw, time = reentries[0]
            print(f"  First GPS re-entry after {reentry_after:g} s "
                  f"{excess:.4f}° after subtracting truth motion "
                  f"({raw:.4f}° raw at {time:.2f} s)")
        excess, raw, time = max(reentries)
        print(f"  Max GPS re-entry step after {reentry_after:g} s "
              f"{excess:.3f}° after subtracting truth motion "
              f"({raw:.3f}° raw at {time:.2f} s)")
    else:
        print(f"  No GPS re-entry after {reentry_after:g} s")


def report_stress(rows):
    maneuvers = (
        ("aligned_roll_deg", "Aligned IMU"),
        ("untared_roll_deg", "Mounted without tare"),
        ("tared_roll_deg", "Mounted with tare"),
        ("no_bumps_roll_deg", "Tared without bumps"),
        ("instant_gps_roll_deg", "Tared with instant GPS"),
    )
    print(f"\n{STRESS_TITLE}")
    print(f"{'Run':24} {'Roll RMS':>10} {'Brake/turn-in peak':>19} {'Bump peak':>10}")
    for key, label in maneuvers:
        errors = [(row, abs(float(row[key]) - float(row["truth_roll_deg"])))
                  for row in rows if row[key]]
        overall = rms([error for _, error in errors])
        braking = max(error for row, error in errors if row["brake_turn_in"] == "1")
        bumps = max(error for row, error in errors if row["road_bump"] == "1")
        print(f"{label:24} {overall:9.3f}° {braking:18.3f}° {bumps:9.3f}°")

    final = rows[-1]
    delays = {int(row["gps_epoch_ms"]): int(row["gps_receive_ms"]) - int(row["gps_epoch_ms"])
              for row in rows if row["gps_epoch_ms"]}
    print(f"  GPS latency {sum(delays.values()) / len(delays):.1f} ms mean "
          f"({min(delays.values())}–{max(delays.values())} ms)")
    print(f"  GPS fixes rejected by the tared filter: {int(final['gps_rejected_fixes'])} of {len(delays)}")
    print(f"  Measured tare {float(final['tare_roll_deg']):+.3f}° roll, "
          f"{float(final['tare_pitch_deg']):+.3f}° pitch")
    for label, unit in (("accel", "m_s2"), ("gyro", "rad_s")):
        before, after = (
            rms([float(row[f"{kind}_{label}_frame_error_{unit}"])
                 for row in rows if float(row["time_s"]) >= 3.0])
            for kind in ("untared", "tared")
        )
        print(f"  {label.capitalize()} frame error RMS while riding: "
              f"{before:.5f} → {after:.5f} {'m/s²' if label == 'accel' else 'rad/s'}")
    bump_effect = max(abs(float(row["tared_roll_deg"]) - float(row["no_bumps_roll_deg"]))
                      for row in rows if row["tared_roll_deg"] and row["no_bumps_roll_deg"])
    print(f"  Largest difference attributable to the two bumps: {bump_effect:.3f}°")


def verify_wheelie(rows, plot_path):
    pre_lift = [row for row in rows if float(row["time_s"]) < 20.0]
    if any(row["active"] != "0" or row["count"] != "0" for row in pre_lift):
        raise ValueError("False wheelie detection on the uphill approach")
    active = [row for row in rows if row["active"] == "1"]
    final = rows[-1]
    if (not active or final["count"] != "1" or final["active"] != "0"
            or int(final["duration_ms"]) < 250 or float(final["peak_deg"]) < 10):
        raise ValueError("Expected one completed wheelie with valid metrics")
    duration_s = int(final["duration_ms"]) / 1000
    distance_m = float(final["distance_m"])
    if not math.isclose(distance_m, 12.0 * duration_s, abs_tol=0.01):
        raise ValueError("Wheelie distance did not agree with the simulated speed")
    print(f"Wheelie · zero uphill false triggers; one event, {float(final['peak_deg']):.1f}° peak, "
          f"{duration_s:.2f} s, {distance_m:.1f} m")

    fig, axis = plt.subplots(figsize=(10.5, 4), layout="constrained")
    time = values(rows, "time_s")
    axis.axvspan(float(active[0]["time_s"]), float(active[-1]["time_s"]),
                 color="#dcefed", label="Wheelie detected")
    axis.plot(time, values(rows, "grade_deg"), ":", color="#657586", label="Road grade")
    axis.plot(time, values(rows, "true_pitch_deg"), color="#253c56", label="True pitch")
    axis.plot(time, values(rows, "pitch_deg"), "--", color="#007c91", label="Estimated pitch")
    axis.set(title="Wheelie detection on a 10° uphill grade", xlabel="Time (s)", ylabel="Pitch (°)")
    axis.legend(loc="upper left", frameon=False, ncol=2)
    axis.grid(alpha=0.2)
    fig.savefig(plot_path, dpi=160)
    plt.close(fig)


def main():
    configure_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"),
                        help="Native GCC-compatible compiler executable")
    parser.add_argument("--output-dir", type=Path, default=Path("simulation-results"),
                        help="Directory for generated CSVs and plots")
    parser.add_argument("--outage-start", type=float, default=10.0, help="Outage start in seconds")
    parser.add_argument("--outage-end", type=float, default=21.0, help="Outage end in seconds")
    parser.add_argument("--baseline-dir", type=Path,
                        help="Directory containing earlier continuous.csv and dropout.csv for the same outage")
    args = parser.parse_args()
    if not 0 <= args.outage_start < args.outage_end <= DURATION_S:
        parser.error(f"outage must be an increasing interval within 0–{DURATION_S} seconds")

    start, end = args.outage_start, args.outage_end
    if args.baseline_dir is not None:
        try:
            baseline_continuous = read_scenario(args.baseline_dir / "continuous.csv")
            baseline_dropout = read_scenario(args.baseline_dir / "dropout.csv")
        except OSError as error:
            parser.error(f"could not read baseline: {error}")
        report_metrics(baseline_continuous, start, end, "Before · continuous GPS")
        report_metrics(baseline_dropout, start, end, "Before · GPS dropout", reentry_after=end)

    output = args.output_dir.resolve()
    try:
        output.mkdir(parents=True, exist_ok=True)
        with native_engine("simulate_engine", args.cc) as executable:
            simulate(executable, output, start, end, args.baseline_dir is not None)
    except (OSError, subprocess.SubprocessError) as error:
        detail = getattr(error, "stderr", None)
        parser.exit(1, f"Simulation failed: {detail.decode(errors='replace') if detail else error}\n")


def simulate(executable, output, start, end, compare_baseline):
    continuous = run_scenario(executable, output / "continuous.csv")
    outage = run_scenario(executable, output / "dropout.csv", start, end)
    plot_comparison(continuous, outage, start, end, output / "lean_ekf.png")
    prefix = "After · " if compare_baseline else ""
    report_metrics(continuous, start, end, prefix + "Continuous GPS")
    report_metrics(outage, start, end, prefix + "GPS dropout", reentry_after=end)
    stress = run_scenario(executable, output / "lean_ekf_stress.csv", "--stress")
    plot_stress(stress, output / "lean_ekf_stress.png")
    report_stress(stress)
    wheelie = run_scenario(executable, output / "lean_ekf_wheelie.csv", "--wheelie")
    verify_wheelie(wheelie, output / "lean_ekf_wheelie.png")
    print(f"Plot and CSV files: {output}")


if __name__ == "__main__":
    main()
