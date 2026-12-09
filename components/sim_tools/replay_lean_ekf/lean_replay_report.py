"""Write a self-contained, interactive browser report for an EKF result CSV."""

import csv
import html
import json
import math
from pathlib import Path


from host.runtime import data_path

TEMPLATE = data_path(__file__, "lean_replay_report.html")


def write_report(csv_path, report_path):
    with csv_path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        expected = {"time_s", "roll_deg", "pitch_deg", "aiding"}
        if not expected.issubset(reader.fieldnames or ()):
            raise ValueError("the report needs a replay CSV with time_s, roll_deg, pitch_deg, and aiding")
        samples = []
        for row in reader:
            try:
                time = float(row["time_s"])
                angles = [float(row[key]) if row[key] else None for key in ("roll_deg", "pitch_deg")]
                aiding = int(row["aiding"])
                marked = int(row.get("marked") or "0")
                if (not math.isfinite(time) or time < 0 or aiding not in range(4) or marked not in (0, 1)
                        or any(angle is not None and not math.isfinite(angle) for angle in angles)
                        or (samples and time < samples[-1][0])):
                    raise ValueError
            except (TypeError, ValueError) as error:
                raise ValueError(f"invalid replay sample on CSV line {reader.line_num}") from error
            samples.append([time, *angles, aiding, marked])
    if not samples:
        raise ValueError("the replay CSV contains no samples")

    template = TEMPLATE.read_text(encoding="utf-8")
    report_path.write_text(template.replace("<!-- REPLAY_SAMPLES -->", json.dumps(samples, separators=(",", ":")))
                           .replace("<!-- REPLAY_NAME -->", html.escape(csv_path.name)), encoding="utf-8")
