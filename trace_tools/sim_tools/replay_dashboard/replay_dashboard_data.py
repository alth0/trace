"""Adapt recorder payloads and native EKF output to dashboard time series."""

import bisect
import csv
import math
from pathlib import Path
import tempfile

from replay_lean_ekf.replay_lean_ekf import (GPS_FIELDS, GPS_LIMITS, IMU_FIELDS, MT07_HEADER, MT07_LAYOUTS,
                             binary_records, bounded_int, gps_fields, nrf_packet_records,
                             run_native_replay, uptime_delta)

G = 9.80665
BRAKE_ENGAGE_M_S2 = -3.0
BRAKE_RELEASE_M_S2 = -2.1
BRAKE_APS_ENGAGE_PCT = 5.0
BRAKE_APS_RELEASE_PCT = 6.0
BRAKE_MIN_HOLD_S = 0.1


class VirtualBrake:
    """Offline Schmitt trigger using gravity-free forward acceleration."""
    def __init__(self):
        self.active = False
        self.engaged = 0.0

    def update(self, time, forward, aps):
        if forward is None or aps is None or not math.isfinite(forward) or not math.isfinite(aps):
            self.active = False
            return None
        if not self.active:
            if aps < BRAKE_APS_ENGAGE_PCT and forward <= BRAKE_ENGAGE_M_S2:
                self.active = True
                self.engaged = time
        elif time - self.engaged >= BRAKE_MIN_HOLD_S - 1e-9 and (
                aps >= BRAKE_APS_RELEASE_PCT or forward >= BRAKE_RELEASE_M_S2):
            self.active = False
        return self.active


def interpolate(rows, t, gap=0.5):
    """Interpolate continuous columns while leaving capture gaps empty."""
    i = bisect.bisect_right(rows, t, key=lambda row: row[0])
    if i and rows[i - 1][0] == t:
        return rows[i - 1][1:]
    if not 0 < i < len(rows):
        return ()
    lo, hi = rows[i - 1:i + 1]
    dt = hi[0] - lo[0]
    if dt > gap:
        return ()
    return tuple(a + (b - a) * (t - lo[0]) / dt if a is not None and b is not None else None
                 for a, b in zip(lo[1:], hi[1:]))


def number(row, field):
    text = row.get(field)
    if text is None or text.strip() == "":
        return None
    result = float(text)
    if not math.isfinite(result):
        raise ValueError(f"{field} must be finite")
    return result


def processed_rows(rows):
    attitude, speed, force, route, engine, markers = [], [], [], [], [], []
    for row in rows:
        t = number(row, "time_s")
        if t is None or t < 0:
            raise ValueError("Processed CSV rows require nonnegative time_s")
        roll, pitch = (number(row, field) for field in ("roll_deg", "pitch_deg"))
        mode = number(row, "aiding")
        if roll is not None or pitch is not None:
            attitude.append([t, roll, pitch, mode, False])
        kmh = number(row, "speed_kmh")
        if kmh is not None:
            speed.append([t, kmh])
        forward, right = (number(row, field) for field in ("longitudinal_g", "lateral_g"))
        if forward is not None or right is not None:
            force.append([t, forward, right])
        lat, lon = (number(row, field) for field in ("latitude_deg", "longitude_deg"))
        if lat is not None and lon is not None and abs(lat) <= 90 and abs(lon) <= 180:
            route.append([t, lat, lon, kmh])
        rpm, gear = (number(row, field) for field in ("rpm", "gear"))
        if rpm is not None or gear is not None:
            engine.append(engine_row(t, rpm, gear))
        if number(row, "marked"):
            markers.append(t)
    return attitude, speed, force, route, engine, markers


def engine_row(t, rpm, gear):
    return [t, rpm if rpm is not None and rpm >= 0 else None,
            int(gear) if gear is not None and gear in range(8) else None]


def vehicle_row(t, fields):
    mask, gear_tcs, flags, pulses, water, air, rear, front, aps, tps, command = fields

    def valid(bit, value):
        return value if mask & (1 << bit) else None

    return [t, dict(
        ecu_gear=valid(0, gear_tcs & 7), tcs=valid(0, (gear_tcs >> 3) & 15),
        pwr=valid(0, (flags & 3) + 1), pwr_dash=valid(10, ((flags >> 2) & 3) + 1),
        pulses=valid(0, pulses), starter=valid(0, bool(flags & 16)),
        first_start=valid(1, bool(flags & 32)),
        neutral=valid(4, bool(flags & 128)), brake=valid(11, bool(flags & 64)),
        water=valid(3, water * .625 - 30), air=valid(3, air * .625 - 30),
        rear=valid(5, rear / 100), front=valid(9, front / 100),
        aps=valid(6, aps * 100 / 31672), tps=valid(7, tps * 100 / 2310.4),
        command=valid(8, command * 100 / 144.4))]


def raw_records(path):
    if path.suffix.lower() == ".mlog":
        yield from ((t, k, f, marked) for _, t, k, f, marked in binary_records(path))
        return
    with path.open(encoding="utf-8-sig", newline="") as stream:
        if path.suffix.lower() == ".csv":
            reader = csv.DictReader(stream)
            for row in reader:
                # The shared parser validates raw packets and their integer bounds.
                kind = row.get("kind")
                t = bounded_int(row["timestamp_ms"], "timestamp_ms", (0, 0xffffffff))
                marked = bounded_int(row.get("marked") or "0", "marked", (0, 1))
                if kind in ("imu", "gps"):
                    names, limits = (IMU_FIELDS, ((-32768, 32767),) * 6) if kind == "imu" else (GPS_FIELDS, GPS_LIMITS)
                    data = [bounded_int(row[key], key, limit) for key, limit in zip(names, limits)]
                    yield t, 2 if kind == "imu" else 5, data, marked
                elif kind == "position":
                    valid = int(row.get("position_valid") or 0)
                    lat, lon, alt, speed, fix, sv = (
                        int(row.get(key) or 0) for key in ("latitude_e7", "longitude_e7",
                        "altitude_mm", "ground_speed_cm_s", "fix_type", "satellites"))
                    yield t, 3, (lat, lon, alt, speed, fix | (0x80 if valid else 0), sv), marked
                else:
                    raise ValueError(f"Unknown telemetry CSV kind: {kind!r}")
        else:
            yield from ((t, k, f, marked) for _, t, k, f, marked in nrf_packet_records(stream))


def mount_matrix(angles):
    r, p, y = map(math.radians, angles)
    sr, cr, sp, cp, sy, cy = math.sin(r), math.cos(r), math.sin(p), math.cos(p), math.sin(y), math.cos(y)
    return ((cy * cp, cy * sp * sr - sy * cr, cy * sp * cr + sy * sr),
            (sy * cp, sy * sp * sr + cy * cr, sy * sp * cr - cy * sr),
            (-sp, cp * sr, cp * cr))


def imu_forces(imu, attitude, mount, accel_range):
    matrix = mount_matrix(mount)
    force = []
    angles = [row[:3] for row in attitude]
    for time_ms, fields in imu:
        t = time_ms / 1000
        orientation = interpolate(angles, t, 0.25)
        if not orientation or None in orientation:
            continue
        r, p = map(math.radians, orientation)
        x, y, z = (sum(a * b for a, b in zip(axis, fields[:3])) * accel_range / 32768
                   for axis in matrix)
        sr, cr = math.sin(r), math.cos(r)
        force.append([t, math.cos(p) * x + math.sin(p) * (sr * y + cr * z), cr * y - sr * z])
    return force


def gps_forces(gps):
    points = []
    for (t0, a), (t1, b) in zip(gps, gps[1:]):
        dt = ((b[0] - a[0]) % 604800000) / 1000
        north, east = (a[1] + b[1]) / 2000, (a[2] + b[2]) / 2000
        speed = math.hypot(north, east)
        if not (a[4] and b[4] and max(a[3], b[3]) <= 500 and 0.05 <= dt <= 0.4 and speed > 2):
            continue
        dn, de = (b[1] - a[1]) / (1000 * dt), (b[2] - a[2]) / (1000 * dt)
        if math.hypot(dn, de) <= 18:
            points.append([t1 / 1000, (dn * north + de * east) / (G * speed),
                           (de * north - dn * east) / (G * speed)])
    return points


def wheelie_marker(t, peak, duration, distance):
    return {"t": t, "kind": "wheelie", "label": "Wheelie",
            "peak_deg": peak, "duration_s": duration, "distance_m": distance,
            "detail": f"{peak:.1f}° peak · {duration:.2f} s · {distance:.1f} m"}


def infer_wheelies(attitude, speed):
    """Estimate wheelie events from recorded attitude where detector flags are absent."""
    grade = None
    lift = -math.inf
    landing = None
    active = None
    events = []
    previous = None
    for row in attitude:
        t, roll, pitch, _, _ = row
        if pitch is None or roll is None:
            continue
        velocity = interpolate(speed, t)
        v = (velocity[0] or 0) / 3.6 if velocity else 0
        dt = t - previous[0] if previous else 0
        if grade is None or not 0 < dt <= 0.25:
            if active and active[2] >= 0.25:
                events.append(wheelie_marker(*active))
            grade, lift, landing, active = pitch, -math.inf, None, None
            previous = t, pitch
            continue
        rate = math.radians((pitch - previous[1]) / dt)
        previous = t, pitch
        relative = pitch - grade
        if active:
            if relative > 5 and v > 2.5:
                active[1] = max(active[1], relative)
                active[2] += dt
                active[3] += v * dt
                landing = None
            elif landing is None:
                landing = t
            elif t - landing >= 0.08:
                if active[2] >= 0.25:
                    events.append(wheelie_marker(*active))
                active, lift = None, -math.inf
        else:
            if rate > 0.20:
                lift = t
            if t - lift <= 0.25 and v > 4.2 and abs(roll) < 18 and (relative > 10 or pitch > 14):
                active, landing = [t, relative, 0.0, 0.0], None
            elif abs(rate) < 0.08 and abs(roll) < 12:
                grade += relative * dt / (6.5 + dt)
        row[4] = active is not None
    if active and active[2] >= 0.25:
        events.append(wheelie_marker(*active))
    return events


def native_attitude(events, cc, mount, accel_range):
    origin = events[0][0] / 1000
    with tempfile.TemporaryDirectory(prefix="mt07-native-") as directory:
        output = Path(directory) / "attitude.csv"
        run_native_replay(events, [], output, cc, mount, accel_range, wheelies=True)
        with output.open(newline="") as stream:
            rows = list(csv.DictReader(stream))
    attitude, markers = [], []
    count = 0
    start = None
    for row in rows:
        t = float(row["time_s"]) + origin
        active = row["wheelie_active"] == "1"
        if active and start is None:
            start = t
        new_count = int(row["wheelie_count"] or count)
        if not active and start is not None:
            if new_count > count:
                markers.append(wheelie_marker(start, float(row["wheelie_peak_pitch_deg"]),
                                              int(row["wheelie_duration_ms"]) / 1000,
                                              float(row["wheelie_distance_m"])))
            start = None
        count = new_count
        attitude.append([t, number(row, "roll_deg"), number(row, "pitch_deg"),
                         int(row["aiding"]), active])
    if start is not None and int(row["wheelie_duration_ms"]) >= 250:
        markers.append(wheelie_marker(start, float(row["wheelie_peak_pitch_deg"]),
                                      int(row["wheelie_duration_ms"]) / 1000,
                                      float(row["wheelie_distance_m"])))
    return attitude, markers


def finish_ride(name, attitude, speed, force, route, engine, marks, wheelies, compare,
                raw, details, vehicle=None, raw_inputs=False):
    vehicle = vehicle or []
    # Same 200 ms wheel-speed window as the native companions.
    history = []
    source = None
    for t, frame in vehicle:
        next_source = "rear" if frame.get("rear") is not None else "front" if frame.get("front") is not None else None
        if next_source != source or not next_source or (history and t - history[-1][0] > .5):
            history = []
        source = next_source
        frame["decel"] = None
        if next_source is None:
            continue
        if history and t == history[-1][0]:
            continue
        history.append((t, frame[next_source] / 3.6))
        while len(history) > 1 and t - history[1][0] >= .2 - 1e-9:
            history.pop(0)
        dt = t - history[0][0]
        if .2 - 1e-9 <= dt <= .5:
            frame["decel"] = max(0, (history[0][1] - history[-1][1]) / dt)
    # Current captures carry the authoritative firmware result. Older captures
    # use wheel-speed deceleration or the already gravity-free road-frame force.
    brake = VirtualBrake()
    for t, frame in vehicle:
        recorded = frame.get("brake")
        if recorded is not None:
            if recorded and not brake.active:
                brake.engaged = t
            brake.active = recorded
            continue
        decel = frame.get("decel")
        forward = -decel if decel is not None else None
        if forward is None:
            values = interpolate(force, t, .25)
            if values and values[0] is not None:
                forward = values[0] * G
        frame["brake"] = brake.update(t, forward, frame.get("aps"))
    if not raw_inputs and not any((attitude, speed, force, route, engine, vehicle)):
        raise ValueError("No ride telemetry was found")
    marks_sorted = sorted(set(marks))
    markers = [{"t": t, "label": "Recorded marker", "kind": "mark", "detail": ""}
               for i, t in enumerate(marks_sorted) if not i or t - marks_sorted[i - 1] > 0.18]
    markers.extend(wheelies)
    extrema = []
    for label, rows, col, sign, units, kind in (
        ("Max Left Lean", attitude, 1, -1, "°", "lean"), ("Max Right Lean", attitude, 1, 1, "°", "lean"),
        ("Max Speed", speed, 1, 1, " km/h", "speed"), ("Maximum Deceleration", force, 1, -1, " g", "brake"),
    ):
        point = max((row for row in rows if row[col] is not None and sign * row[col] > 0),
                    key=lambda row: sign * row[col], default=None)
        value = abs(point[col]) if point else None
        extrema.append(value)
        if point:
            markers.append({"t": point[0], "label": label, "detail": f"{value:.2f}{units}", "kind": kind})
    tracks = (attitude, speed, force, route, compare, engine, vehicle)
    end = max((track[-1][0] for track in tracks if track), default=0)
    return dict(name=name, duration=end, attitude=attitude, speed=speed, force=force, route=route,
                compare=compare, engine=engine, vehicle=vehicle, markers=sorted(markers, key=lambda m: m["t"]),
                maxima=extrema, raw=raw, details=details)


def load_ride(path, name, cc=None, mount=(0, 0, 0), accel_range=8, include_raw=False):
    if path.suffix.lower() == ".csv":
        with path.open(encoding="utf-8-sig", newline="") as stream:
            reader = csv.DictReader(stream)
            if "time_s" in (reader.fieldnames or ()):
                if cc:
                    raise ValueError("EKF replay requires a raw IMU and GPS capture")
                groups = processed_rows(reader)
                attitude, speed, force, route, engine = (
                    sorted(group, key=lambda row: row[0]) for group in groups[:5])
                marks = groups[5]
                wheelies = infer_wheelies(attitude, speed)
                return finish_ride(name, attitude, speed, force, route, engine, marks, wheelies, [], False,
                                   "Processed CSV · wheelies inferred from pitch and speed")
    start = None
    velocity_fields_encoded = path.suffix.lower() != ".csv"
    attitude, route, speed, engine, vehicle, marks, imu, gps = [], [], [], [], [], [], [], []
    positions, fixes = [], []
    for t_ms, kind, fields, marked in raw_records(path):
        if start is None and kind != 6:
            start = t_ms
        if start is None:
            continue
        offset = uptime_delta(t_ms, start)
        if offset < 0:
            continue
        t = offset / 1000
        if marked:
            marks.append(t)
        if kind == 2:
            imu.append((offset, fields))
        elif kind == 5:
            gps.append((offset, gps_fields(fields) if velocity_fields_encoded else fields))
        elif kind == 3:
            if include_raw:
                positions.append([t, *fields])
            if fields[4] & 0x80:
                lat, lon, altitude, cm_s, _, satellites = fields
                fixes.append([t, altitude / 1000, satellites])
                speed.append([t, cm_s * 0.036])
                route.append([t, lat / 1e7, lon / 1e7, cm_s * 0.036])
        elif kind == 4:
            roll, pitch, mode = fields
            attitude.append([t, roll / 100 if mode else None, pitch / 100 if mode else None, mode, False])
        elif kind == 8:
            rpm, gear, valid = fields
            engine.append(engine_row(t, rpm, gear) if valid == 1 else [t, None, None])
        elif kind == 12:
            vehicle.append(vehicle_row(t, fields))
    imu.sort(key=lambda row: row[0])
    gps.sort(key=lambda row: row[0])
    attitude.sort(key=lambda row: row[0])
    route.sort(key=lambda row: row[0])
    engine.sort(key=lambda row: row[0])
    vehicle.sort(key=lambda row: row[0])
    if not speed:
        speed = [[t / 1000, math.hypot(f[1], f[2]) * 0.0036] for t, f in gps if f[4]]
    speed.sort(key=lambda row: row[0])
    original = attitude
    comparison = []
    raw = bool(imu and gps)
    if cc:
        if not raw:
            raise ValueError("EKF replay requires raw IMU and GPS velocity packets")
        indexed = {(t, kind): fields for kind, records in (("I", imu), ("G", gps)) for t, fields in records}
        events = [(t, kind, fields) for (t, kind), fields in sorted(indexed.items())]
        attitude, wheelies = native_attitude(events, cc, mount, accel_range)
        comparison = original
        details = "Production C EKF · marks from wheelie detector"
        if not any(row[1] is not None for row in attitude):
            details += " · no initialization, capture needs a stationary start"
    else:
        wheelies = infer_wheelies(attitude, speed)
        details = ("Recorded attitude · wheelies inferred from pitch and speed" if attitude else
                   "Raw capture · run EKF to estimate attitude and wheelies" if raw else
                   "Recorded inputs · no attitude solution")
    force = imu_forces(imu, attitude, mount, accel_range)
    force_source = "IMU projected to road axes"
    if not force:
        force = gps_forces(gps)
        force_source = "G from GPS velocity differences"
    if force:
        details += " · " + force_source
    result = finish_ride(name, attitude, speed, force, route, engine, marks, wheelies, comparison, raw, details, vehicle,
                         raw_inputs=bool(imu or gps or positions))
    if not include_raw:
        # Keep chip rates in counts. MotoLog doesn't encode the configured range.
        result["gyro"] = [[t / 1000, *fields[3:6]] for t, fields in imu]
        result["fixes"] = sorted(fixes)
        result["accuracy"] = [[t / 1000, fields[3] / 1000] for t, fields in gps if fields[4]]
        result["duration"] = max(result["duration"], *(rows[-1][0] / 1000 if rows else 0
                                                      for rows in (imu, gps)))
    if include_raw:
        # The overlay gauge builder needs recorded inputs in addition to the
        # aggregated charts. Keep these out of the web dashboard JSON by default.
        result["imu"] = [[offset / 1000, *fields] for offset, fields in imu]
        result["gps"] = [[offset / 1000, *fields] for offset, fields in gps]
        result["position"] = sorted(positions, key=lambda row: row[0])
        result["duration"] = max(result["duration"], *(rows[-1][0] if rows else 0
                                                       for rows in (result["imu"], result["gps"], result["position"])))
    return result


def smooth_profile(t, points):
    i = bisect.bisect_right(points, t, key=lambda row: row[0])
    if i >= len(points):
        return points[-1][1], 0.0
    lo, hi = points[i - 1:i + 1]
    dt = hi[0] - lo[0]
    u = (t - lo[0]) / dt
    delta = hi[1] - lo[1]
    return lo[1] + delta * u * u * (3 - 2 * u), delta / dt * 6 * u * (1 - u)


def sample_capture():
    """Generate an MotoLog v1 ride with measured signals and recorded attitude."""
    speed_points = [(0, 0), (1, 0), (10, 25), (16, 23), (19, 12), (26, 19), (31, 24),
                    (34, 11), (41, 22), (48, 23), (53, 29), (57, 27), (62, 13), (69, 20), (77, 0)]
    roll_points = [(0, 0), (16, 0), (19, 35), (22, 38), (25, 0), (30, 0), (33, -39),
                   (35, -42), (37, 27), (40, 31), (44, 0), (56, 0), (60, -34), (63, -32),
                   (68, 0), (77, 0)]
    lift_points = [(0, 0), (49.8, 0), (50.12, 23), (51.3, 25), (51.75, 0), (77, 0)]
    # User-specified approximate 2025 MT-07 road speed per 1000 RPM.
    kmh_per_krpm = (8.4, 11.5, 14.5, 17.5, 20.2, 22.6)
    gear = 0
    last_shift = -1.0
    brake = VirtualBrake()
    heading = 0.4
    lat, lon = 47.691, 8.641
    pitch = 0.0
    log = bytearray(MT07_HEADER)

    def append(key, *values):
        log.extend(bytes([key]) + MT07_LAYOUTS[key].pack(*values))

    for t_ms in range(0, 77001, 20):
        t = t_ms / 1000
        speed, forward = smooth_profile(t, speed_points)
        bank, bank_rate = map(math.radians, smooth_profile(t, roll_points))
        lift, _ = smooth_profile(t, lift_points)
        p_rate = (math.radians(lift + 0.7 * forward) - pitch) / 0.24
        pitch += p_rate * 0.02
        lateral = G * math.tan(bank) if speed > 1 else 0.0
        yaw = lateral / speed if speed > 1 else 0.0
        heading += yaw * 0.02
        north, east = speed * math.cos(heading), speed * math.sin(heading)
        lat += north * 0.02 / 111195
        lon += east * 0.02 / (111195 * math.cos(math.radians(lat)))
        sr, cr, sp, cp = math.sin(bank), math.cos(bank), math.sin(pitch), math.cos(pitch)
        down = sp * forward - cp * G
        a = (cp * forward + sp * G, cr * lateral + sr * down, -sr * lateral + cr * down)
        gyro = (bank_rate - yaw * sp + 0.002, cr * p_rate + sr * cp * yaw,
                -sr * p_rate + cr * cp * yaw)
        append(2, t_ms, *(round(x * 32768 / (8 * G)) for x in a),
               *(round(math.degrees(x) * 32768 / 1000) for x in gyro))
        append(4, t_ms, round(math.degrees(bank) * 100), round(math.degrees(pitch) * 100),
               0 if t < 0.5 else 3 if speed > 4 else 2)
        if t_ms % 100 == 0:
            append(3, t_ms, round(lat * 1e7), round(lon * 1e7), 410000, round(speed * 100), 0x83, 12)
            append(5, t_ms, (1 << 31) | t_ms, round(north * 1000), round(east * 1000), 100)
            throttle = max(0, min(1, .2 + forward / 5)) if speed > .3 else 0.0
            if speed <= .3:
                gear = 0
            elif gear == 0:
                gear = 1
                last_shift = t
            elif t - last_shift >= .35:
                rpm_now = speed * 3600 / kmh_per_krpm[gear - 1]
                upshift_rpm = 6500 + 3000 * throttle if forward > .35 else 4700
                if gear < 6 and forward >= -.2 and rpm_now >= upshift_rpm:
                    gear += 1
                    last_shift = t
                elif gear > 1 and rpm_now < (4200 if forward < -.5 else 2300):
                    lower_rpm = speed * 3600 / kmh_per_krpm[gear - 2]
                    if lower_rpm < 7000:
                        gear -= 1
                        last_shift = t
            rpm = max(1200, round(speed * 3600 / kmh_per_krpm[gear - 1])) if gear else 1200
            starter = .2 <= t < .8
            if t < .8:
                rpm = 250 if starter else 0
            append(8, t_ms, rpm, gear, 1)
            wheel = round(speed * 360)
            mask = (0x7fb & ~(1 << 4)) | (1 << 11)
            brake_active = brake.update(t, forward, throttle * 100)
            flags = 1 | (1 << 2) | (16 if starter else 0) | (32 if t >= .8 else 0) | (64 if brake_active else 0)
            append(12, t_ms, mask, gear | (2 << 3), flags, min(255, round(speed * .23)),
                   192, 88, wheel, wheel, round(throttle * 31672),
                   round(throttle * 2310.4), round(throttle * 144.4))
    return bytes(log)
