"""Replay MT07 binary, CSV, or nRF Connect captures through the firmware EKF."""

import argparse
import csv
from itertools import count
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import webbrowser

from lean_replay_report import write_report


PROJECT = Path(__file__).resolve().parents[1]
NOTIFICATION = re.compile(
    r"Notification received from 4d740700-92b6-4ceb-91e2-9214783b(000[2-6]),"
    r"\s*value:\s*\(0x\)\s*([0-9a-f]{2}(?:[- ]+[0-9a-f]{2})*)",
    re.IGNORECASE,
)
IMU = struct.Struct("<I6h")
GPS = struct.Struct("<IIiiI")
MT07_HEADER = b"MT07LOG\x01"
MT07_LAYOUTS = {
    2: IMU,
    3: struct.Struct("<IiiiHBB"),
    4: struct.Struct("<IhhB"),
    5: GPS,
    6: struct.Struct("<IhhhB"),
}
POSITION_VALID = 1 << 31
UPTIME_WRAP = 1 << 32
IMU_FIELDS = tuple(f"{sensor}{axis}_raw" for sensor in ("a", "g") for axis in "xyz")
GPS_FIELDS = ("gps_epoch_ms", "north_mm_s", "east_mm_s", "speed_accuracy_mm_s", "position_valid")
GPS_LIMITS = ((0, 604_799_999), (-2**31, 2**31 - 1), (-2**31, 2**31 - 1),
              (0, UPTIME_WRAP - 1), (0, 1))


def gps_fields(fields):
    epoch_flags, north, east, accuracy = fields
    return (epoch_flags & (POSITION_VALID - 1), north, east, accuracy,
            int(bool(epoch_flags & POSITION_VALID)))


def binary_records(log):
    with log.open("rb") as stream:
        if stream.read(len(MT07_HEADER)) != MT07_HEADER:
            raise ValueError("unrecognized MT07 binary capture header or version")
        for index in count(1):
            tag = stream.read(1)
            if not tag:
                break
            kind = tag[0] & 0x7f
            layout = MT07_LAYOUTS.get(kind)
            if layout is None:
                raise ValueError(f"unknown MT07 packet type {kind} in record {index}")
            payload = stream.read(layout.size)
            if len(payload) != layout.size:
                print(f"Ignoring incomplete final MT07 record {index}.", file=sys.stderr)
                break
            timestamp, *fields = layout.unpack(payload)
            yield index, timestamp, kind, fields, int(bool(tag[0] & 0x80))


def binary_replay_records(log):
    for index, timestamp, kind, fields, marked in binary_records(log):
        if kind == 2:
            yield index, timestamp, "I", fields, marked
        elif kind == 5:
            yield index, timestamp, "G", gps_fields(fields), marked
        elif marked:
            yield index, timestamp, "P", (), marked


def capture_records(log):
    if log.suffix.lower() == ".mt07":
        yield from binary_replay_records(log)
    else:
        with log.open(encoding="utf-8-sig", newline="") as stream:
            yield from csv_records(stream) if log.suffix.lower() == ".csv" else nrf_records(stream)


def nrf_packet_records(stream, kinds=MT07_LAYOUTS):
    for line_number, line in enumerate(stream, 1):
        match = NOTIFICATION.search(line)
        if not match:
            continue
        suffix, hex_payload = match.groups()
        kind = int(suffix, 16)
        if kind not in kinds:
            continue
        payload = bytes.fromhex(hex_payload.replace("-", " "))
        layout = MT07_LAYOUTS[kind]
        if len(payload) != layout.size:
            raise ValueError(f"line {line_number} has {len(payload)} bytes for {suffix}, "
                             f"expected {layout.size}")
        timestamp, *fields = layout.unpack(payload)
        yield line_number, timestamp, kind, fields, 0


def nrf_records(stream):
    for line, timestamp, kind, fields, _ in nrf_packet_records(stream, (2, 5)):
        if kind == 2:
            yield line, timestamp, "I", fields, 0
        else:
            yield line, timestamp, "G", gps_fields(fields), 0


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
    for line_number, timestamp, kind, fields, marked in capture_records(log):
        if first_timestamp is None:
            first_timestamp = timestamp
        offset = uptime_delta(timestamp, first_timestamp)
        if marked:
            markers.add(offset)
        if kind == "P":
            continue
        previous_offset = latest.get(kind)
        if previous_offset is not None and offset < previous_offset:
            raise ValueError(f"device timestamp moved backward at record {line_number}. "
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


def uptime_delta(timestamp, origin):
    return (timestamp - origin + UPTIME_WRAP // 2) % UPTIME_WRAP - UPTIME_WRAP // 2


def export_device_estimates(log, output):
    rows = []
    markers = set()
    origin = None
    for index, timestamp, kind, fields, marked in binary_records(log):
        if origin is None and (kind != 6 or marked):
            origin = timestamp
        if marked:
            markers.add(uptime_delta(timestamp, origin))
        if kind != 4:
            continue
        roll, pitch, aiding = fields
        if aiding not in range(4):
            raise ValueError(f"invalid aiding state in MT07 record {index}")
        offset = uptime_delta(timestamp, origin)
        if rows and offset < rows[-1][0]:
            raise ValueError(f"lean timestamp moved backward in MT07 record {index}")
        rows.append((offset, roll, pitch, aiding))
    if not rows:
        raise ValueError("the capture contains no onboard lean samples")
    start = min(0, rows[0][0])
    marker_times = iter(sorted(min(value, rows[-1][0]) for value in markers))
    next_marker = next(marker_times, None)
    with output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(("time_s", "roll_deg", "pitch_deg", "aiding", "marked"))
        for offset, roll, pitch, aiding in rows:
            marked = next_marker is not None and next_marker <= offset
            while next_marker is not None and next_marker <= offset:
                next_marker = next(marker_times, None)
            writer.writerow((f"{(offset - start) / 1000:.3f}", roll / 100 if aiding else "",
                             pitch / 100 if aiding else "", aiding, int(marked)))
    print(f"Exported {len(rows)} onboard lean samples into {output}")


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


def run_native_replay(events, markers, output, cc, mount, accel_range=None, *,
                      gyro_range=None, wheelies=False):
    command_args = [*map(str, mount)]
    if accel_range is not None:
        command_args.append(str(accel_range))
    if gyro_range is not None:
        command_args.extend(["--gyro-range", str(gyro_range)])
    if wheelies:
        command_args.append("--wheelies")
    compiler = shutil.which(cc)
    if compiler is None:
        raise FileNotFoundError(f"Native compiler not found: {cc}")
    env = dict(os.environ)
    env["PATH"] = str(Path(compiler).resolve().parent) + os.pathsep + env["PATH"]
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        temp_dir = Path(temp)
        exe = (temp_dir / ("replay.exe" if os.name == "nt" else "replay")).resolve()
        subprocess.run([compiler, "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I", "main", "-I", "../components/bmi270_imu/include",
                        "main/lean_ekf.c", "tools/replay_lean_ekf.c",
                        "-lm", "-o", str(exe)], cwd=PROJECT, env=env, check=True,
                       capture_output=True, timeout=60)
        with tempfile.TemporaryFile(mode="w+t", newline="") as inputs:
            writer = csv.writer(inputs, lineterminator="\n")
            writer.writerows(replay_records(events, markers))
            inputs.seek(0)
            result = temp_dir / "output.csv"
            with result.open("wb") as stream:
                subprocess.run([str(exe), *command_args], stdin=inputs,
                               stdout=stream, env=env, check=True, stderr=subprocess.PIPE, timeout=60)
        result.replace(output)


def replay(args):
    events, markers = read_events(args.log)
    run_native_replay(events, markers, args.output, args.cc, args.mount, args.accel_range,
                      gyro_range=args.gyro_range)
    imu_count = sum(kind == "I" for _, kind, _ in events)
    print(f"Replayed {imu_count} IMU and {len(events) - imu_count} GPS samples into {args.output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="MT07 binary capture, telemetry CSV, or nRF Connect text log")
    parser.add_argument("--output", type=Path, default=Path("lean_replay.csv"))
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"),
                        help="Native GCC-compatible compiler executable")
    parser.add_argument("--mount", type=finite_angle, nargs=3, default=(0, 0, 0),
                        metavar=("ROLL", "PITCH", "YAW"), help="IMU mounting angles in degrees")
    parser.add_argument("--accel-range", type=float, metavar="G",
                        help="Accelerometer full scale in g (default: 8)")
    parser.add_argument("--gyro-range", type=int, choices=(125, 250, 500, 1000, 2000),
                        help="Gyroscope full scale in degrees/s (default: 1000)")
    input_mode = parser.add_mutually_exclusive_group()
    input_mode.add_argument("--plot-only", action="store_true", help="Plot an existing replay CSV")
    input_mode.add_argument("--device-estimate", action="store_true",
                            help="Use the actual onboard lean saved in an MT07 binary capture")
    parser.add_argument("--no-plot", action="store_true", help="Write the CSV only")
    parser.add_argument("--plot-output", type=Path, help="Override the report HTML path")
    parser.add_argument("--no-browser", action="store_true", help="Save the report without opening it")
    args = parser.parse_args()
    if args.device_estimate and args.log.suffix.lower() != ".mt07":
        parser.error("--device-estimate requires an .mt07 capture")
    if not args.plot_only and args.log.resolve() == args.output.resolve():
        parser.error("choose an output path different from the capture log")
    csv_path = args.log if args.plot_only else args.output
    report_path = args.plot_output or csv_path.with_suffix(".html")
    if not args.no_plot and report_path.resolve() in (args.log.resolve(), csv_path.resolve()):
        parser.error("choose an HTML report path different from the input and replay CSV")
    try:
        if args.device_estimate:
            export_device_estimates(args.log, args.output)
        elif not args.plot_only:
            replay(args)
        if not args.no_plot:
            write_report(csv_path, report_path)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        detail = getattr(error, "stderr", None)
        parser.exit(1, f"Replay failed: {detail.decode(errors='replace').strip() if detail else error}\n")
    if not args.no_plot:
        print(f"Interactive report: {report_path.resolve()}")
        if not args.no_browser and sys.stdout.isatty():
            webbrowser.open(report_path.resolve().as_uri())


if __name__ == "__main__":
    main()
