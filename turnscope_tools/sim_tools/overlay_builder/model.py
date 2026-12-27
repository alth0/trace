"""Time-aligned MT07 data and portable widget layout descriptions."""
from bisect import bisect_right
from dataclasses import asdict, dataclass, field, fields
import json
import math
from pathlib import Path
import tempfile

from replay_dashboard.replay_dashboard_data import load_ride, sample_capture
from gauge_model import GaugeDefinition, RACE_MODULES, race_hud_definition


WIDGETS = {
    "rpm": ("Tachometer", 320, 320),
    "rpm_bar": ("Segmented tachometer", 480, 150),
    "speed": ("Speedometer", 300, 225),
    "gear": ("Gear", 190, 190),
    "lean": ("Lean angle", 300, 210),
    "horizon": ("Artificial horizon", 300, 300),
    "decel": ("DECEL", 220, 280),
    "gg": ("G-G friction circle", 300, 300),
    "map": ("GPS route & info", 420, 318),
    "symbols": ("Event symbols", 248, 88),
    "throttle": ("Throttle", 320, 240),
    "wheelie": ("Wheelie", 350, 190),
    "street": ("Street dashboard", 750, 405),
    "race_hud": ("Race HUD", 1400, 320),
    "temps": ("Temperatures & modes", 340, 180),
    "custom": ("Custom gauge", 640, 300),
}
SPEED_SOURCES = ("Auto", "GPS", "Front wheel", "Rear wheel")
ENGINE_STALE_SECONDS = .5
SHIFT_HOLD_SECONDS = 1.0


@dataclass
class Widget:
    kind: str
    x: float = .05
    y: float = .05
    w: float = .2
    h: float = .23
    rotation: float = 0
    color: str = "#58f0ca"
    text_color: str = "#f3fbff"
    background: str = "#0b1720"
    opacity: float = 1.0
    panel: bool = True
    panel_opacity: float = .77
    font: str = "Bahnschrift"
    font_scale: float = 1.0
    source: str = "Auto"
    maximum: int = 12000
    redline: int = 10500
    gauge: GaugeDefinition | None = None
    hidden_race_modules: list[str] = field(default_factory=list)

    def __post_init__(self):
        if self.kind == "custom" and self.gauge is None:
            self.gauge = GaugeDefinition.example()
            self.panel = False

    def dimensions(self):
        if self.kind == "custom":
            return self.gauge.width, self.gauge.height
        return WIDGETS[self.kind][1:]

    def editable_gauge(self):
        if self.kind == "race_hud":
            return race_hud_definition(self.color, self.text_color, self.background,
                                       self.panel, self.panel_opacity, self.font, self.font_scale,
                                       self.source, self.maximum, self.redline, tuple(sorted(self.hidden_race_modules)))
        return self.gauge

    def display_name(self):
        return self.gauge.name if self.kind == "custom" else WIDGETS[self.kind][0]

    @classmethod
    def create(cls, kind, aspect=16 / 9):
        _, width, height = WIDGETS[kind]
        w = min(.56, width / 1600)
        widget = cls(kind, .05, .05, w, min(.82, w * aspect * height / width))
        if kind == "race_hud":
            widget.color = "#00e8d0"
            widget.background = "#11171c"
            widget.panel_opacity = .92
        elif kind == "symbols":
            widget.panel = False
        return widget

    @classmethod
    def from_dict(cls, data):
        if not isinstance(data, dict) or data.get("kind") not in WIDGETS:
            raise ValueError("Unknown widget type")
        allowed = {f.name for f in fields(cls)}
        values = {k: v for k, v in data.items() if k in allowed}
        if data["kind"] == "custom":
            values["gauge"] = GaugeDefinition.from_dict(data["gauge"]) if data.get("gauge") is not None else GaugeDefinition.example()
        else:
            values["gauge"] = None
        widget = cls(**values)
        if widget.kind == "race_hud":
            hidden = widget.hidden_race_modules
            if not isinstance(hidden, list) or any(not isinstance(key, str) or key not in RACE_MODULES for key in hidden):
                raise ValueError("Invalid hidden Race HUD modules")
            widget.hidden_race_modules = sorted(set(hidden))
        else:
            widget.hidden_race_modules = []
        for key in ("x", "y", "w", "h", "rotation", "opacity", "panel_opacity", "font_scale"):
            value = getattr(widget, key)
            if not isinstance(value, (int, float)) or not math.isfinite(value):
                raise ValueError("Invalid widget geometry or style")
        if not (.025 <= widget.w <= 1 and .025 <= widget.h <= 1 and
                0 <= widget.x <= 1 - widget.w + 1e-8 and 0 <= widget.y <= 1 - widget.h + 1e-8):
            raise ValueError("Widget is outside the composition")
        if not (0 <= widget.opacity <= 1 and 0 <= widget.panel_opacity <= 1 and
                .6 <= widget.font_scale <= 1.4 and -180 <= widget.rotation <= 180):
            raise ValueError("Invalid widget style")
        if widget.source not in SPEED_SOURCES or not isinstance(widget.font, str):
            raise ValueError("Invalid speed source or font")
        for key in ("color", "text_color", "background"):
            value = getattr(widget, key)
            if not isinstance(value, str) or len(value) != 7 or value[0] != "#":
                raise ValueError("Invalid widget color")
            int(value[1:], 16)
        if not isinstance(widget.maximum, int) or not isinstance(widget.redline, int) or not 1000 <= widget.redline <= widget.maximum <= 20000:
            raise ValueError("Invalid tachometer range")
        if not isinstance(widget.panel, bool):
            raise ValueError("Invalid panel setting")
        return widget


def preset(name):
    if name == "Race HUD":
        widget = Widget.create("race_hud")
        widget.x, widget.y, widget.w, widget.h = .11, .66, .78, .78*(16/9)*320/1400
        return [widget]
    if name == "Street":
        return [Widget("street", .22, .58, .56, .38), Widget("horizon", .83, .06, .14, .25)]
    if name == "Minimal":
        return [Widget("speed", .04, .72, .18, .24, panel=False),
                Widget("gear", .22, .78, .10, .18, panel=False),
                Widget("lean", .76, .75, .21, .22, panel=False)]
    # Aligned independent widgets with native aspect ratios on the 16:9 canvas.
    # Keep both instrument groups inside the 5% safe area.
    aspect, gap, left, right, bottom = 16/9, .008, .05, .95, .95
    speed_height = .19
    speed_width = speed_height * 300/225/aspect
    gear_width = speed_height/aspect
    engine_width = speed_width+gap+gear_width
    engine_height = engine_width*aspect*150/480
    engine_y = bottom-engine_height
    speed_y = engine_y-gap-speed_height
    dynamics_height = .235
    lean_width = dynamics_height*300/210/aspect
    gg_width = dynamics_height/aspect
    map_width = .235
    map_height = map_width*aspect*318/420
    symbol_width = .15
    symbol_height = symbol_width*aspect*88/248
    return [
        Widget("rpm_bar", left, engine_y, engine_width, engine_height),
        Widget("speed", left, speed_y, speed_width, speed_height),
        Widget("gear", left+speed_width+gap, speed_y, gear_width, speed_height),
        Widget("lean", right-lean_width, bottom-dynamics_height, lean_width, dynamics_height),
        Widget("gg", right-lean_width-gap-gg_width, bottom-dynamics_height, gg_width, dynamics_height),
        Widget("map", right-map_width, .05, map_width, map_height),
        Widget("symbols", left, speed_y-gap-symbol_height, symbol_width, symbol_height, panel=False),
    ]


def save_layout(path, widgets, offset, resolution):
    data = {"version": 1, "offset_s": offset, "resolution": resolution,
            "widgets": [asdict(widget) for widget in widgets]}
    Path(path).write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def load_layout(path):
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(data, dict) or data.get("version") != 1:
        raise ValueError("Unsupported layout version")
    offset = data.get("offset_s", 0)
    if not isinstance(offset, (float, int)) or not math.isfinite(offset) or abs(offset) > 86400:
        raise ValueError("Invalid video offset")
    resolution = data.get("resolution", "1080p")
    if resolution not in ("720p", "1080p", "1440p", "4K", "Portrait 1080p"):
        raise ValueError("Unknown output resolution")
    widgets = data.get("widgets")
    if not isinstance(widgets, list) or len(widgets) > 100:
        raise ValueError("Invalid widget list")
    return [Widget.from_dict(widget) for widget in widgets], offset, resolution


class Track:
    def __init__(self, rows):
        self.rows = rows
        self.times = [row[0] for row in rows]

    def neighbors(self, t, gap):
        i = bisect_right(self.times, t)
        if not i or t - self.times[i - 1] > gap:
            return None, None, 0
        left = self.rows[i - 1]
        if i >= len(self.rows) or self.times[i] - left[0] > gap:
            return left, None, 0
        right = self.rows[i]
        return left, right, (t - left[0]) / (right[0] - left[0])

    def continuous(self, t, columns, gap=.5):
        left, right, fraction = self.neighbors(t, gap)
        if left is None:
            return (None,) * len(columns)
        return tuple(self.blend(left[c], right[c], fraction) if right else left[c] for c in columns)

    @staticmethod
    def blend(a, b, fraction):
        if a is None:
            return None
        if b is None or fraction == 0:
            return a
        return a + (b - a) * fraction

    def discrete(self, t, gap):
        return self.neighbors(t, gap)[0]


def build_display_gears(rows):
    """Store the held value and expiry for each engine sample, independent of seek order."""
    result = []
    previous_time, previous_gear = None, None
    held, deadline = None, None
    for t, _, gear in rows:
        if gear == 7:
            continuous = previous_time is not None and t-previous_time <= ENGINE_STALE_SECONDS
            if not continuous or previous_gear != 7:
                held = previous_gear if continuous and previous_gear in range(7) else None
                deadline = t+SHIFT_HOLD_SECONDS
            result.append((held, deadline))
        else:
            result.append((gear if gear in range(7) else None, None))
        previous_time, previous_gear = t, gear
    return result


class Ride:
    """Uses the existing replay parser, including validity masks and derived DECEL."""
    def __init__(self, data):
        self.name = data["name"]
        self.duration = data["duration"]
        self.details = data["details"]
        self.markers = data["markers"]
        self.recorded_marker_times = sorted(m["t"] for m in self.markers if m["kind"] == "mark")
        self.tracks = {key: Track(data.get(key, [])) for key in
                       ("attitude", "speed", "force", "route", "engine", "vehicle", "imu", "gps", "position")}
        self.display_gears = build_display_gears(self.tracks["engine"].rows)
        self.wheelies = [m for m in self.markers if m["kind"] == "wheelie"]
        self.wheelie_times = [m["t"] for m in self.wheelies]
        self.distance = [0.0]
        speeds = self.tracks["speed"].rows
        for a, b in zip(speeds, speeds[1:]):
            dt = b[0]-a[0]
            increment = dt*(a[1]+b[1])/7.2 if 0 < dt <= 1.5 and a[1] is not None and b[1] is not None else 0
            self.distance.append(self.distance[-1]+increment)
        rows = self.tracks["route"].rows
        self.route = []
        self.bounds = None
        if rows:
            latitude = rows[0][1]
            cos_lat = math.cos(math.radians(latitude))
            points = [(row[0], (row[2] - rows[0][2]) * cos_lat, -(row[1] - latitude)) for row in rows]
            step = max(1, math.ceil(len(points) / 700))
            self.route = points[::step]
            if self.route[-1] != points[-1]:
                self.route.append(points[-1])
            self.bounds = (min(p[1] for p in points), min(p[2] for p in points),
                           max(p[1] for p in points), max(p[2] for p in points))
        self.cos_lat = math.cos(math.radians(rows[0][1])) if rows else 1
        self.origin = (rows[0][1], rows[0][2]) if rows else (0, 0)

    @classmethod
    def open(cls, path, cc=None):
        path = Path(path)
        if path.suffix.lower() != ".mt07":
            raise ValueError("Choose an MT07LOG version 1 (.mt07) capture")
        return cls(load_ride(path, path.name, cc, include_raw=True))

    @classmethod
    def sample(cls):
        with tempfile.TemporaryDirectory(prefix="turnscope-studio-sample-") as directory:
            path = Path(directory) / "sample.mt07"
            path.write_bytes(sample_capture())
            return cls(load_ride(path, "Sample ride · Rhine loop", include_raw=True))

    def frame(self, t):
        if not 0 <= t <= self.duration:
            return Frame(self, t)
        tracks = self.tracks
        roll, pitch = tracks["attitude"].continuous(t, (1, 2))
        gps, = tracks["speed"].continuous(t, (1,), 1.5)
        forward, right = tracks["force"].continuous(t, (1, 2))
        rpm, = tracks["engine"].continuous(t, (1,))
        engine = tracks["engine"].discrete(t, ENGINE_STALE_SECONDS)
        attitude = tracks["attitude"].discrete(t, .5)
        v1, v2, fraction = tracks["vehicle"].neighbors(t, 1)
        vehicle = dict(v1[1]) if v1 else {}
        if v1 and v2:
            for key in ("front", "rear", "water", "air", "aps", "tps", "command", "decel"):
                vehicle[key] = Track.blend(v1[1].get(key), v2[1].get(key), fraction)
        lat, lon = tracks["route"].continuous(t, (1, 2), 2)
        point = ((lon - self.origin[1]) * self.cos_lat, -(lat - self.origin[0])) if lat is not None and lon is not None else None
        force = tracks["force"]
        end = bisect_right(force.times, t)
        start = bisect_right(force.times, t - 2)
        trail = [row for row in force.rows[start:end:max(1, (end-start)//35)] if row[1] is not None and row[2] is not None]
        i = bisect_right(self.wheelie_times, t)
        event = self.wheelies[i - 1] if i else None
        return Frame(self, t, rpm, engine[2] if engine else None, gps, roll, pitch, forward, right,
                     vehicle, bool(attitude and attitude[4]), event, point, trail)

    def displayed_gear(self, t):
        track = self.tracks["engine"]
        index = bisect_right(track.times, t)-1
        if not 0 <= t <= self.duration or index < 0 or t-track.times[index] > ENGINE_STALE_SECONDS:
            return None
        gear, deadline = self.display_gears[index]
        return gear if deadline is None or t <= deadline+1e-9 else None

    def marker_active(self, t):
        index = bisect_right(self.recorded_marker_times, t)-1
        return index >= 0 and t-self.recorded_marker_times[index] < 1.0

    def distance_at(self, t):
        track = self.tracks["speed"]
        i = bisect_right(track.times, t)-1
        if i < 0:
            return 0
        distance = self.distance[i]
        if i+1 < len(track.rows):
            left, right, _ = track.neighbors(t, 1.5)
            if left and right and left[1] is not None and right[1] is not None:
                v, = track.continuous(t, (1,), 1.5)
                distance += (t-left[0])*(left[1]+v)/7.2
        return distance


@dataclass
class Frame:
    ride: Ride
    t: float
    rpm: float | None = None
    gear: int | None = None
    gps: float | None = None
    roll: float | None = None
    pitch: float | None = None
    forward: float | None = None
    right: float | None = None
    vehicle: dict | None = None
    wheelie: bool = False
    event: dict | None = None
    point: tuple | None = None
    trail: list | None = None

    @property
    def display_gear(self):
        if self.gear in range(7):
            return self.gear
        return self.ride.displayed_gear(self.t) if self.gear == 7 else None

    def speed(self, source):
        vehicle = self.vehicle or {}
        if source == "GPS":
            return self.gps, "GPS"
        if source == "Front wheel":
            return vehicle.get("front"), "FRONT WHEEL"
        if source == "Rear wheel":
            return vehicle.get("rear"), "REAR WHEEL"
        if vehicle.get("front") is not None:
            return vehicle["front"], "FRONT WHEEL"
        if vehicle.get("rear") is not None:
            return vehicle["rear"], "REAR WHEEL"
        return self.gps, "GPS"
