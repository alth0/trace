"""Replay an MT07 Telemetry CSV or nRF Connect log through the firmware EKF."""

import argparse
import csv
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import webbrowser

from lean_replay_report import write_report


PROJECT = Path(__file__).resolve().parents[1]
NOTIFICATION = re.compile(
    r"Notification received from 4d740700-92b6-4ceb-91e2-9214783b(0002|0005),"
    r"\s*value:\s*\(0x\)\s*([0-9a-f]{2}(?:[- ]+[0-9a-f]{2})*)",
    re.IGNORECASE,
)
IMU = struct.Struct("<I6h")
GPS = struct.Struct("<IIiiI")
POSITION_VALID = 1 << 31
UPTIME_WRAP = 1 << 32
IMU_FIELDS = tuple(f"{sensor}{axis}_raw" for sensor in ("a", "g") for axis in "xyz")
GPS_FIELDS = ("gps_epoch_ms", "north_mm_s", "east_mm_s", "speed_accuracy_mm_s", "position_valid")
GPS_LIMITS = ((0, 604_799_999), (-2**31, 2**31 - 1), (-2**31, 2**31 - 1),
              (0, UPTIME_WRAP - 1), (0, 1))


def nrf_records(stream):
    for line_number, line in enumerate(stream, 1):
        match = NOTIFICATION.search(line)
        if not match:
            continue
        suffix, hex_payload = match.groups()
        payload = bytes.fromhex(hex_payload.replace("-", " "))
        layout = IMU if suffix == "0002" else GPS
        if len(payload) != layout.size:
            raise ValueError(f"line {line_number} has {len(payload)} bytes for {suffix}, "
                             f"expected {layout.size}")
        timestamp, *fields = layout.unpack(payload)
        kind = "I" if layout is IMU else "G"
        if kind == "G":
            epoch_flags, north, east, accuracy = fields
            fields = [epoch_flags & (POSITION_VALID - 1), north, east, accuracy,
                      int(bool(epoch_flags & POSITION_VALID))]
        yield line_number, timestamp, kind, fields, 0


def bounded_int(value, name, limits):
    try:
        integer = int(value)
    except (ValueError, TypeError) as error:
        raise ValueError(f"{name} must be an integer") from error
    low, high = limits
    if not low <= integer <= high:
        raise ValueError(f"{name} is outside {low} through {high}")
    return integer


def csv_records(stream):
    reader = csv.DictReader(stream)
    required = {"kind", "timestamp_ms", *IMU_FIELDS, *GPS_FIELDS}
    missing = required.difference(reader.fieldnames or ())
    if missing:
        raise ValueError(f"capture CSV is missing columns {', '.join(sorted(missing))}")
    for row in reader:
        try:
            marked = bounded_int(row.get("marked") or "0", "marked", (0, 1))
            if row["kind"] == "imu":
                kind, names, limits = "I", IMU_FIELDS, ((-32768, 32767),) * len(IMU_FIELDS)
            elif row["kind"] == "gps":
                kind, names, limits = "G", GPS_FIELDS, GPS_LIMITS
            elif row["kind"] == "position":
                if not marked:
                    continue
                kind, names, limits = "P", (), ()
            else:
                raise ValueError("unknown sample kind")
            timestamp = bounded_int(row["timestamp_ms"], "timestamp_ms", (0, UPTIME_WRAP - 1))
            fields = [bounded_int(row[name], name, allowed)
                      for name, allowed in zip(names, limits)]
        except ValueError as error:
            raise ValueError(f"line {reader.line_num} has an invalid value. {error}") from error
        yield reader.line_num, timestamp, kind, fields, marked


def read_events(log):
    events = []
    markers = set()
    latest = {}
    first_timestamp = None
    with log.open(encoding="utf-8-sig", newline="") as stream:
        records = csv_records(stream) if log.suffix.lower() == ".csv" else nrf_records(stream)
        for line_number, timestamp, kind, fields, marked in records:
            if first_timestamp is None:
                first_timestamp = timestamp
            offset = (timestamp - first_timestamp + UPTIME_WRAP // 2) % UPTIME_WRAP
            offset -= UPTIME_WRAP // 2
            if marked:
                markers.add(offset)
            if kind == "P":
                continue
            previous_offset = latest.get(kind)
            if previous_offset is not None and offset < previous_offset:
                raise ValueError(f"device timestamp moved backward on line {line_number}. "
                                 "Use a log from one boot.")
            if offset == previous_offset:
                continue
            latest[kind] = offset
            events.append((offset, kind, fields))
    if "I" not in latest or "G" not in latest:
        raise ValueError("the capture needs both IMU (783b0002) and GPS replay (783b0005) samples")
    # BLE can deliver the streams out of order. Feed GPS first on a timestamp tie.
    events.sort(key=lambda event: (event[0], event[1]))
    # A marked GPS packet after the final IMU still belongs to this recording.
    return events, sorted({min(timestamp, latest["I"]) for timestamp in markers})


def replay_records(events, markers):
    origin = events[0][0]
    marker_index = 0
    for timestamp, kind, fields in events:
        if kind == "I":
            # Include markers seen on GPS rows between this IMU update and the previous one.
            previous_index = marker_index
            while marker_index < len(markers) and markers[marker_index] <= timestamp:
                marker_index += 1
            yield kind, timestamp - origin, *fields, int(marker_index != previous_index)
        else:
            yield kind, timestamp - origin, *fields


def finite_angle(value):
    angle = float(value)
    if not math.isfinite(angle) or abs(angle) > 360:
        raise argparse.ArgumentTypeError("mounting angles must be within ±360 degrees")
    return angle


def replay(args):
    events, markers = read_events(args.log)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        temp_dir = Path(temp)
        exe = (temp_dir / ("replay.exe" if os.name == "nt" else "replay")).resolve()
        subprocess.run([args.cc, "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I", "main", "main/lean_ekf.c", "tools/replay_lean_ekf.c",
                        "-lm", "-o", str(exe)], cwd=PROJECT, check=True)
        with tempfile.TemporaryFile(mode="w+t", newline="") as inputs:
            writer = csv.writer(inputs, lineterminator="\n")
            writer.writerows(replay_records(events, markers))
            inputs.seek(0)
            result = temp_dir / "output.csv"
            with result.open("wb") as stream:
                subprocess.run([str(exe), *map(str, args.mount)], stdin=inputs,
                               stdout=stream, check=True)
        result.replace(args.output)
    imu_count = sum(kind == "I" for _, kind, _ in events)
    print(f"Replayed {imu_count} IMU and {len(events) - imu_count} GPS samples into {args.output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="MT07 Telemetry capture CSV or nRF Connect text log")
    parser.add_argument("--output", type=Path, default=Path("lean_replay.csv"))
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"),
                        help="Native GCC-compatible compiler executable")
    parser.add_argument("--mount", type=finite_angle, nargs=3, default=(0, 0, 0),
                        metavar=("ROLL", "PITCH", "YAW"), help="IMU mounting angles in degrees")
    plot_mode = parser.add_mutually_exclusive_group()
    plot_mode.add_argument("--plot-only", action="store_true", help="Plot an existing replay CSV")
    plot_mode.add_argument("--no-plot", action="store_true", help="Write the CSV only")
    parser.add_argument("--plot-output", type=Path, help="Override the report HTML path")
    parser.add_argument("--no-browser", action="store_true", help="Save the report without opening it")
    args = parser.parse_args()
    if not args.plot_only and args.log.resolve() == args.output.resolve():
        parser.error("choose an output path different from the capture log")
    csv_path = args.log if args.plot_only else args.output
    report_path = args.plot_output or csv_path.with_suffix(".html")
    if not args.no_plot and report_path.resolve() in (args.log.resolve(), csv_path.resolve()):
        parser.error("choose an HTML report path different from the input and replay CSV")
    try:
        if not args.plot_only:
            replay(args)
        if not args.no_plot:
            write_report(csv_path, report_path)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Replay failed: {error}\n")
    if not args.no_plot:
        print(f"Interactive report: {report_path.resolve()}")
        if not args.no_browser and sys.stdout.isatty():
            webbrowser.open(report_path.resolve().as_uri())


if __name__ == "__main__":
    main()
