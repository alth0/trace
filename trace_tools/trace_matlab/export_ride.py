"""Convert TRACE captures to numeric matrices for MATLAB readmatrix."""
import csv
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sim_tools"))
from replay_lean_ekf.replay_lean_ekf import read_events, replay_records


def export(capture, folder):
    events, markers = read_events(capture)
    with (folder / "imu.csv").open("w", newline="") as imu, (folder / "gps.csv").open("w", newline="") as gps:
        writers = {"I": csv.writer(imu), "G": csv.writer(gps)}
        for kind, *row in replay_records(events, markers):
            writers[kind].writerow(row)


if __name__ == "__main__":
    export(Path(sys.argv[1]), Path(sys.argv[2]))
