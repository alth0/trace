"""Portable custom gauge descriptions and signal bindings for MT07 rides."""
from dataclasses import asdict, dataclass, field, fields
import json
from functools import lru_cache
import math
import os
from pathlib import Path
import tempfile


ELEMENTS = {
    "label": "Static text",
    "value": "Live value",
    "bar": "Bar meter",
    "arc": "Arc meter",
    "dial": "Needle gauge",
    "indicator": "Status light",
    "shape": "Shape / panel",
    "line": "Line",
    "race_module": "Race HUD module",
}
SIGNAL_FORMATS = ("Auto", "Number", "Gear", "On / Off", "EKF mode")
ALIGNMENTS = ("Left", "Center", "Right")
ORIENTATIONS = ("Horizontal", "Vertical")
SHAPES = ("Rounded rectangle", "Rectangle", "Ellipse")
CONDITIONS = (">=", "<=", "==", "!=")


@dataclass(frozen=True)
class SignalSpec:
    label: str
    unit: str
    minimum: float
    maximum: float
    decimals: int
    get: object
    format: str = "Number"


def vehicle(key):
    return lambda frame: (frame.vehicle or {}).get(key)


def attr(key):
    return lambda frame: getattr(frame, key)


def recorded(frame, key, column, gap, scale=1, continuous=True):
    track = frame.ride.tracks[key]
    if continuous:
        value, = track.continuous(frame.t, (column,), gap)
    else:
        row = track.discrete(frame.t, gap)
        value = row[column] if row else None
    return None if value is None else value*scale


def position(frame, column, scale=1):
    return valid_recorded(frame, "position", column, 5, 0x80, 2, scale)


def gps_velocity(frame, column, scale=1):
    return valid_recorded(frame, "gps", column, 5, 1, 1, scale)


def valid_recorded(frame, key, column, flag, mask, gap, scale):
    track = frame.ride.tracks[key]
    left, right, amount = track.neighbors(frame.t, gap)
    if not left or not int(left[flag]) & mask:
        return None
    value = left[column]
    if right and int(right[flag]) & mask:
        value = track.blend(value, right[column], amount)
    return None if value is None else value*scale


def wheelie_event(frame, key):
    event = frame.event
    if not event:
        return None
    elapsed = frame.t-event["t"]
    if frame.wheelie and 0 <= elapsed <= event.get("duration_s", 0)+.25:
        if key == "duration_s":
            return elapsed
        if key == "distance_m":
            return max(0, frame.ride.distance_at(frame.t)-frame.ride.distance_at(event["t"]))
        # Peak is a completed-event metric, so avoid showing a future peak.
        return None
    if frame.wheelie or elapsed < event.get("duration_s", 0):
        return None
    return event.get(key)


SIGNALS = {
    "rpm": SignalSpec("Engine · RPM", "rpm", 0, 12000, 0, attr("rpm")),
    "gear": SignalSpec("Engine · Gear", "", 0, 7, 0, attr("gear"), "Gear"),
    "ecu_gear": SignalSpec("Engine · ECU gear", "", 0, 7, 0, vehicle("ecu_gear"), "Gear"),
    "speed": SignalSpec("Speed · Auto (wheel / GPS)", "km/h", 0, 200, 0, lambda f: f.speed("Auto")[0]),
    "front": SignalSpec("Speed · Front wheel", "km/h", 0, 200, 1, vehicle("front")),
    "rear": SignalSpec("Speed · Rear wheel", "km/h", 0, 200, 1, vehicle("rear")),
    "gps_speed": SignalSpec("Speed · GPS", "km/h", 0, 200, 1, attr("gps")),
    "decel": SignalSpec("Vehicle · Wheel deceleration", "m/s²", 0, 12, 1, vehicle("decel")),
    "aps": SignalSpec("Vehicle · Throttle grip / APS", "%", 0, 100, 1, vehicle("aps")),
    "tps": SignalSpec("Vehicle · Throttle valve / TPS", "%", 0, 100, 1, vehicle("tps")),
    "command": SignalSpec("Vehicle · Commanded throttle", "%", 0, 100, 1, vehicle("command")),
    "water": SignalSpec("Vehicle · Coolant temperature", "°C", -30, 130, 1, vehicle("water")),
    "air": SignalSpec("Vehicle · Air temperature", "°C", -30, 80, 1, vehicle("air")),
    "tcs": SignalSpec("Vehicle · TCS level", "", 0, 2, 0, vehicle("tcs")),
    "pwr": SignalSpec("Vehicle · PWR", "", 1, 2, 0, vehicle("pwr")),
    "pwr_dash": SignalSpec("Vehicle · Displayed PWR", "", 1, 2, 0, vehicle("pwr_dash")),
    "pulses": SignalSpec("Vehicle · Rear wheel pulses", "", 0, 255, 0, vehicle("pulses")),
    "starter": SignalSpec("Vehicle · Starter active", "", 0, 1, 0, vehicle("starter"), "On / Off"),
    "first_start": SignalSpec("Vehicle · First start", "", 0, 1, 0, vehicle("first_start"), "On / Off"),
    "neutral": SignalSpec("Vehicle · Neutral switch", "", 0, 1, 0, vehicle("neutral"), "On / Off"),
    "roll": SignalSpec("Attitude · Signed lean / roll", "°", -65, 65, 1, attr("roll")),
    "lean_abs": SignalSpec("Attitude · Absolute lean", "°", 0, 65, 1,
                           lambda f: abs(f.roll) if f.roll is not None else None),
    "pitch": SignalSpec("Attitude · Pitch", "°", -45, 45, 1, attr("pitch")),
    "ekf_mode": SignalSpec("Attitude · EKF aiding mode", "", 0, 3, 0,
                           lambda f: recorded(f, "attitude", 3, .5, continuous=False), "EKF mode"),
    "long_g": SignalSpec("Attitude · Longitudinal G", "g", -1.5, 1.5, 2, attr("forward")),
    "lat_g": SignalSpec("Attitude · Lateral G", "g", -1.5, 1.5, 2, attr("right")),
    "wheelie": SignalSpec("Wheelie · Active", "", 0, 1, 0,
                          lambda f: f.wheelie if f.pitch is not None else None, "On / Off"),
    "wheelie_peak": SignalSpec("Wheelie · Last completed peak", "°", 0, 70, 1, lambda f: wheelie_event(f, "peak_deg")),
    "wheelie_time": SignalSpec("Wheelie · Duration", "s", 0, 30, 2, lambda f: wheelie_event(f, "duration_s")),
    "wheelie_distance": SignalSpec("Wheelie · Distance", "m", 0, 500, 1, lambda f: wheelie_event(f, "distance_m")),
    "latitude": SignalSpec("GNSS · Latitude", "°", -90, 90, 6, lambda f: position(f, 1, 1e-7)),
    "longitude": SignalSpec("GNSS · Longitude", "°", -180, 180, 6, lambda f: position(f, 2, 1e-7)),
    "altitude": SignalSpec("GNSS · Altitude", "m", -500, 4000, 1, lambda f: position(f, 3, .001)),
    "fix": SignalSpec("GNSS · Fix type", "", 0, 5, 0,
                       lambda f: int(value) & 15 if (value := recorded(f, "position", 5, 2, continuous=False)) is not None else None),
    "satellites": SignalSpec("GNSS · Satellites", "", 0, 40, 0, lambda f: recorded(f, "position", 6, 2, continuous=False)),
    "gps_valid": SignalSpec("GNSS · Velocity validity", "", 0, 1, 0,
                             lambda f: recorded(f, "gps", 5, 1, continuous=False), "On / Off"),
    "north_speed": SignalSpec("GNSS · North velocity", "m/s", -50, 50, 2, lambda f: gps_velocity(f, 2, .001)),
    "east_speed": SignalSpec("GNSS · East velocity", "m/s", -50, 50, 2, lambda f: gps_velocity(f, 3, .001)),
    "speed_accuracy": SignalSpec("GNSS · Speed accuracy", "m/s", 0, 2, 2, lambda f: gps_velocity(f, 4, .001)),
    "distance": SignalSpec("Session · GPS distance", "km", 0, 100, 2,
                           lambda f: f.ride.distance_at(f.t)/1000 if f.ride.tracks["speed"].rows else None),
    "time": SignalSpec("Session · Recording time", "s", 0, 120, 1, attr("t")),
    "gps_epoch": SignalSpec("GNSS · GPS time of week", "s", 0, 604800, 3,
                            lambda f: recorded(f, "gps", 1, 1, .001, continuous=False)),
}
for i, axis in enumerate("XYZ"):
    SIGNALS[f"accel_{axis.lower()}"] = SignalSpec(
        f"IMU · Accel {axis} (stock ±8g)", "g", -8, 8, 2,
        lambda f, column=i+1: recorded(f, "imu", column, .5, 8/32768))
    SIGNALS[f"gyro_{axis.lower()}"] = SignalSpec(
        f"IMU · Gyro {axis} (stock ±1000°/s)", "°/s", -1000, 1000, 1,
        lambda f, column=i+4: recorded(f, "imu", column, .5, 1000/32768))
    SIGNALS[f"accel_{axis.lower()}_raw"] = SignalSpec(
        f"IMU · Accel {axis} raw", "counts", -32768, 32767, 0,
        lambda f, column=i+1: recorded(f, "imu", column, .5))
    SIGNALS[f"gyro_{axis.lower()}_raw"] = SignalSpec(
        f"IMU · Gyro {axis} raw", "counts", -32768, 32767, 0,
        lambda f, column=i+4: recorded(f, "imu", column, .5))


def signal_value(frame, key):
    if not 0 <= frame.t <= frame.ride.duration:
        return None
    value = SIGNALS[key].get(frame)
    return value if isinstance(value, (int, float)) and math.isfinite(value) else None


def bound_value(element, frame):
    value = signal_value(frame, element.signal)
    if value is None:
        return None
    result = value*element.value_scale+element.value_offset
    return result if math.isfinite(result) else None


def formatted_value(value, key, fmt, decimals):
    if value is None:
        return "—"
    if fmt == "Auto":
        fmt = SIGNALS[key].format
    if fmt == "Gear":
        return "N" if value == 0 else str(int(value)) if value in range(1, 7) else "SHIFT" if value == 7 else "—"
    if fmt == "On / Off":
        return "ON" if value else "OFF"
    if fmt == "EKF mode":
        return ("INIT", "GYRO", "GRAVITY", "GPS")[int(value)] if value in range(4) else "—"
    return f"{value:.{decimals}f}"


@dataclass
class GaugeElement:
    kind: str
    name: str = ""
    signal: str = "rpm"
    text: str = ""
    suffix: str = ""
    value_format: str = "Auto"
    decimals: int = 0
    value_scale: float = 1.0
    value_offset: float = 0.0
    x: float = .12
    y: float = .12
    w: float = .45
    h: float = .22
    rotation: float = 0
    opacity: float = 1
    visible: bool = True
    color: str = "#58f0ca"
    text_color: str = "#f3fbff"
    track_color: str = "#29404e"
    warning_color: str = "#ff576e"
    border_color: str = "#47616e"
    font: str = "Bahnschrift"
    font_size: int = 36
    bold: bool = True
    italic: bool = False
    align: str = "Center"
    minimum: float = 0
    maximum: float = 12000
    warning: bool = False
    threshold: float = 10500
    condition: str = ">="
    orientation: str = "Horizontal"
    segments: int = 1
    start_angle: float = 135
    sweep: float = 270
    stroke: float = 12
    ticks: int = 5
    tick_labels: bool = False
    shape: str = "Rounded rectangle"
    corner: float = 8
    fill_opacity: float = 1
    module: str = "rpm_strip"
    tick_scale: float = 1.0

    @classmethod
    def create(cls, kind):
        if kind == "race_module":
            return create_race_module("rpm_strip")
        element = cls(kind, name=ELEMENTS[kind])
        if kind == "label":
            element.text, element.font_size = "ENGINE SPEED", 22
        elif kind == "value":
            element.suffix = " rpm"
            element.font_size = 56
        elif kind == "bar":
            element.h = .08
            element.segments, element.warning = 24, True
        elif kind in ("arc", "dial"):
            element.w, element.h = .48, .72
            element.warning, element.tick_labels = True, True
        elif kind == "indicator":
            element.w, element.h = .22, .18
            element.text, element.suffix = "ACTIVE", "OFF"
            element.bind("wheelie")
            element.threshold = 1
            element.stroke = 2
        elif kind == "shape":
            element.w, element.h = .6, .35
            element.color, element.stroke, element.fill_opacity = "#10232b", 2, .9
        elif kind == "line":
            element.h, element.stroke = .055, 3
        return element

    def bind(self, key):
        self.signal = key
        self.value_scale, self.value_offset = 1.0, 0.0
        spec = SIGNALS[key]
        self.minimum, self.maximum = spec.minimum, spec.maximum
        self.threshold = 10500 if key == "rpm" else spec.maximum*.875+spec.minimum*.125
        self.decimals = spec.decimals
        if self.kind in ("value", "race_module"):
            self.suffix = (" " + spec.unit) if spec.unit else ""
            self.value_format = "Auto"
        if self.kind == "race_module" and self.module == "rpm_strip":
            self.tick_scale = .001 if key == "rpm" else 1.0

    @classmethod
    def from_dict(cls, data):
        if not isinstance(data, dict) or data.get("kind") not in ELEMENTS:
            raise ValueError("Invalid gauge element type")
        allowed = {f.name for f in fields(cls)}
        e = cls(**{k: v for k, v in data.items() if k in allowed})
        if e.signal not in SIGNALS or e.value_format not in SIGNAL_FORMATS or e.module not in RACE_MODULES:
            raise ValueError("Unknown input signal or value format")
        for key in ("name", "text", "suffix", "font"):
            if not isinstance(getattr(e, key), str) or len(getattr(e, key)) > 240:
                raise ValueError("Invalid gauge text")
        for key in ("color", "text_color", "track_color", "warning_color", "border_color"):
            value = getattr(e, key)
            if not isinstance(value, str) or len(value) != 7 or not value.startswith("#"):
                raise ValueError("Invalid gauge color")
            int(value[1:], 16)
        for key in ("x", "y", "w", "h", "rotation", "opacity", "minimum", "maximum", "threshold",
                    "start_angle", "sweep", "stroke", "corner", "fill_opacity", "value_scale", "value_offset", "tick_scale"):
            value = getattr(e, key)
            if not isinstance(value, (int, float)) or not math.isfinite(value):
                raise ValueError("Invalid gauge geometry or tuning")
        if not (.01 <= e.w <= 1 and .01 <= e.h <= 1 and
                0 <= e.x <= 1-e.w+1e-8 and 0 <= e.y <= 1-e.h+1e-8):
            raise ValueError("Gauge element is outside its canvas")
        if not (-180 <= e.rotation <= 180 and 0 <= e.opacity <= 1 and 0 <= e.fill_opacity <= 1):
            raise ValueError("Invalid gauge opacity or rotation")
        if not (-1e9 <= e.minimum < e.maximum <= 1e9 and -1e9 <= e.threshold <= 1e9 and
                -1e6 <= e.value_scale <= 1e6 and -1e9 <= e.value_offset <= 1e9 and
                -360 <= e.start_angle <= 360 and -360 <= e.sweep <= 360 and abs(e.sweep) >= 1 and
                0 <= e.stroke <= 100 and 0 <= e.corner <= 100 and -1e6 <= e.tick_scale <= 1e6):
            raise ValueError("Invalid gauge range, angles or stroke")
        for key, lo, hi in (("decimals", 0, 6), ("font_size", 6, 300), ("segments", 1, 100), ("ticks", 0, 20)):
            if not isinstance(getattr(e, key), int) or not lo <= getattr(e, key) <= hi:
                raise ValueError("Invalid gauge font, precision, segments or ticks")
        for key, options in (("align", ALIGNMENTS), ("orientation", ORIENTATIONS), ("shape", SHAPES),
                             ("condition", CONDITIONS)):
            if getattr(e, key) not in options:
                raise ValueError("Invalid gauge option")
        if any(not isinstance(getattr(e, key), bool) for key in ("bold", "italic", "warning", "tick_labels", "visible")):
            raise ValueError("Invalid gauge toggle")
        return e


@dataclass
class GaugeDefinition:
    name: str = "Custom gauge"
    width: int = 640
    height: int = 300
    elements: list[GaugeElement] = field(default_factory=list)

    @classmethod
    def example(cls):
        return cls("Custom speed + RPM", 640, 300, [
            GaugeElement("shape", "Background", x=.01, y=.01, w=.98, h=.98,
                         color="#10232b", fill_opacity=.85, stroke=2, corner=18),
            GaugeElement("label", "Speed label", text="GPS / WHEEL SPEED", x=.055, y=.06, w=.62, h=.12,
                         font_size=22, text_color="#9cb1bf", align="Left"),
            GaugeElement("value", "Speed", signal="speed", suffix=" km/h", x=.055, y=.20, w=.59, h=.39,
                         font_size=78, align="Left", maximum=200, threshold=175),
            GaugeElement("value", "Gear", signal="gear", x=.72, y=.14, w=.23, h=.49, font_size=108),
            GaugeElement("label", "RPM label", text="ENGINE SPEED", x=.055, y=.63, w=.45, h=.10,
                         font_size=20, text_color="#9cb1bf", align="Left"),
            GaugeElement("value", "RPM", signal="rpm", suffix=" rpm", x=.56, y=.62, w=.39, h=.13,
                         font_size=28, align="Right", warning=True, threshold=10500),
            GaugeElement("bar", "RPM shift strip", signal="rpm", x=.055, y=.79, w=.89, h=.105,
                         segments=24, warning=True, threshold=10500, corner=3),
        ])

    @classmethod
    def from_dict(cls, data):
        if not isinstance(data, dict):
            raise ValueError("Invalid gauge definition")
        name, width, height = data.get("name"), data.get("width"), data.get("height")
        elements = data.get("elements")
        if not isinstance(name, str) or not name.strip() or len(name) > 80:
            raise ValueError("Gauge name must contain 1–80 characters")
        if not isinstance(width, int) or not isinstance(height, int) or not (64 <= width <= 2048 and 64 <= height <= 2048):
            raise ValueError("Gauge canvas must be 64–2048 pixels in each dimension")
        if not isinstance(elements, list) or len(elements) > 100:
            raise ValueError("Invalid gauge element list")
        return cls(name, width, height, [GaugeElement.from_dict(e) for e in elements])


# Native module bounds retain the proportions of the original Race HUD.
# Each module is nevertheless independently positioned on the gauge canvas.
RACE_MODULES = {
    "chassis": ("Chassis", (0, 0, 1400, 320), 30),
    "rpm_strip": ("RPM shift lights", (230, 5, 1170, 94), 29),
    "gear": ("Gear", (18, 26, 222, 279), 185),
    "speed": ("Speed", (240, 103, 437, 137), 116),
    "rpm_readout": ("RPM readout", (682, 103, 425, 137), 108),
    "lean": ("Lean angle", (1120, 110, 260, 134), 66),
    "throttle": ("Throttle", (240, 248, 548, 64), 26),
    "decel": ("DECEL", (792, 248, 584, 64), 27),
}


def create_race_module(role):
    name, (x, y, w, h), font_size = RACE_MODULES[role]
    element = GaugeElement("race_module", name=name, module=role,
                           x=x/1400, y=y/320, w=w/1400, h=h/320,
                           color="#00e8d0", track_color="#29404e", border_color="#a0b7c8",
                           font_size=font_size, italic=True, bold=True)
    if role == "chassis":
        element.track_color = "#11171c"
        element.fill_opacity = .92
        element.stroke = 3
    elif role == "rpm_strip":
        element.bind("rpm")
        element.segments, element.ticks, element.tick_labels = 24, 5, True
        element.warning, element.stroke, element.tick_scale = True, 4, .001
    elif role == "gear":
        element.bind("gear")
        element.text = "GEAR"
    elif role == "speed":
        element.bind("speed")
        element.suffix, element.decimals = "km/h", 0
    elif role == "rpm_readout":
        element.bind("rpm")
        element.suffix, element.warning = "RPM", True
    elif role == "lean":
        element.bind("roll")
        element.suffix, element.decimals = "°", 0
        element.start_angle, element.sweep, element.ticks, element.stroke = 210, 120, 13, 9
    elif role == "throttle":
        element.bind("aps")
        element.text, element.suffix, element.decimals, element.stroke = "THROTTLE", "%", 0, 1.5
    elif role == "decel":
        element.bind("decel")
        element.text, element.suffix, element.stroke = "DECEL", " m/s²", 1.5
        element.color = "#ff576e"
    return element


@lru_cache(maxsize=64)
def race_hud_definition(color="#00e8d0", text_color="#f3fbff", background="#11171c",
                        panel=True, panel_opacity=.92, font="Bahnschrift", font_scale=1.0,
                        source="Auto", maximum=12000, redline=10500, hidden=()):
    """Read-only default template. Editors take a deep copy before modification."""
    elements = [create_race_module(role) for role in RACE_MODULES]
    for element in elements:
        if element.module != "decel":
            element.color = color
        element.text_color = text_color
        element.font, element.font_size = font, max(6, round(element.font_size*font_scale))
        element.visible = element.module not in hidden
        if element.module == "chassis":
            element.track_color, element.fill_opacity = background, panel_opacity
            element.visible = panel and element.visible
        elif element.module in ("rpm_strip", "rpm_readout"):
            element.maximum, element.threshold = maximum, redline
        elif element.module == "speed":
            element.bind({"Auto": "speed", "GPS": "gps_speed",
                          "Front wheel": "front", "Rear wheel": "rear"}[source])
            element.suffix, element.decimals = "km/h", 0
    separator = GaugeElement("line", "Lower separator", x=240/1400, y=244/320,
                             w=1126/1400, h=4/320, stroke=2, color=color)
    elements.insert(1, separator)
    return GaugeDefinition("Race HUD", 1400, 320, elements)



def save_gauge(path, gauge):
    path = Path(path)
    data = {"version": 1, "gauge": asdict(GaugeDefinition.from_dict(asdict(gauge)))}
    fd, filename = tempfile.mkstemp(prefix=".mt07-gauge-", suffix=".json", dir=path.parent)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            json.dump(data, stream, indent=2)
            stream.write("\n")
        os.replace(filename, path)
    finally:
        Path(filename).unlink(missing_ok=True)


def load_gauge(path):
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(data, dict) or data.get("version") != 1:
        raise ValueError("Unsupported gauge file version")
    return GaugeDefinition.from_dict(data.get("gauge"))
