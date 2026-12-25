#!/usr/bin/env python3
"""Plot BMI270 CSV samples from the ESP32 serial console.

Install dependencies with:
    python -m pip install pyserial matplotlib

Run with:
    python tools\\plot_bmi270.py --port COM5
"""

import argparse
import csv
from collections import deque

import matplotlib.pyplot as plt
from matplotlib.animation import FuncAnimation
import serial


def parse_sample(line):
    """Return one seven-field CSV sample, or None for logs/header lines."""
    try:
        fields = next(csv.reader([line.decode("ascii").strip()]))
        if len(fields) != 7:
            return None
        return tuple(float(value) for value in fields)
    except (UnicodeDecodeError, csv.Error, ValueError):
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="serial port, e.g. COM5")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--window", type=float, default=10.0,
                        help="visible time window in seconds (default: 10)")
    args = parser.parse_args()

    samples = deque()
    pending = bytearray()
    connection = serial.Serial(args.port, args.baud, timeout=0.01)

    figure, (accel_axis, gyro_axis) = plt.subplots(2, 1, sharex=True)
    accel_axis.set_title("BMI270 accelerometer")
    accel_axis.set_ylabel("Acceleration (g)")
    gyro_axis.set_title("BMI270 gyroscope")
    gyro_axis.set_ylabel("Angular rate (deg/s)")
    gyro_axis.set_xlabel("Time since boot (s)")

    accel_lines = [
        accel_axis.plot([], [], label=axis)[0] for axis in ("X", "Y", "Z")
    ]
    gyro_lines = [
        gyro_axis.plot([], [], label=axis)[0] for axis in ("X", "Y", "Z")
    ]
    accel_axis.legend(loc="upper left")
    gyro_axis.legend(loc="upper left")
    figure.tight_layout()

    def update(_frame):
        chunk = connection.read(connection.in_waiting or 1)
        pending.extend(chunk)

        while b"\n" in pending:
            line, _, remainder = pending.partition(b"\n")
            pending[:] = remainder
            sample = parse_sample(line)
            if sample is not None:
                samples.append(sample)

        if not samples:
            return accel_lines + gyro_lines

        latest_ms = samples[-1][0]
        cutoff_ms = latest_ms - args.window * 1000
        while samples and samples[0][0] < cutoff_ms:
            samples.popleft()

        times = [sample[0] / 1000 for sample in samples]
        for axis in range(3):
            accel_lines[axis].set_data(
                times, [sample[axis + 1] for sample in samples]
            )
            gyro_lines[axis].set_data(
                times, [sample[axis + 4] for sample in samples]
            )

        right = max(latest_ms / 1000, 0.01)
        left = max(0, right - args.window)
        accel_axis.set_xlim(left, right)
        accel_axis.relim()
        accel_axis.autoscale_view(scalex=False, scaley=True)
        gyro_axis.relim()
        gyro_axis.autoscale_view(scalex=False, scaley=True)
        return accel_lines + gyro_lines

    animation = FuncAnimation(figure, update, interval=20, blit=False)
    try:
        plt.show()
    finally:
        connection.close()


if __name__ == "__main__":
    main()
