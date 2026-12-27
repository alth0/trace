"""Resolution-independent Qt drawing, shared by preview and video export."""
import math
from functools import lru_cache

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QFont, QFontMetricsF, QImage, QLinearGradient, QPainter, QPainterPath, QPen

from gauge_render import draw_gauge
from gauge_model import signal_value
from host.runtime import data_path


RED = "#ff576e"
GREEN = "#65f5a1"
MUTED = "#a0b7c8"
TRACK = "#29404e"


def clamp(value, lo, hi):
    return max(lo, min(hi, value))


def number(value, digits=0):
    return "—" if value is None else f"{value:.{digits}f}"


def gear_text(gear):
    return "N" if gear == 0 else str(gear) if gear in range(1, 7) else "—"


@lru_cache(maxsize=1)
def wheelie_artwork():
    """The selected high-pitch artwork is a transparent, full-resolution PNG."""
    image = QImage(str(data_path(__file__, "assets/wheelie_high_pitch.png")))
    if image.isNull():
        raise RuntimeError("The bundled wheelie icon could not be loaded")
    return image


def event_symbols(frame):
    active = []
    if (frame.vehicle or {}).get("starter"):
        active.append("starter")
    if frame.wheelie:
        active.append("wheelie")
    return active


def widget_rect(widget, canvas):
    return QRectF(canvas.x() + widget.x * canvas.width(), canvas.y() + widget.y * canvas.height(),
                  widget.w * canvas.width(), widget.h * canvas.height())


def rotation_point(point, center, degrees):
    angle = math.radians(degrees)
    dx, dy = point.x() - center.x(), point.y() - center.y()
    return QPointF(center.x() + dx * math.cos(angle) - dy * math.sin(angle),
                   center.y() + dx * math.sin(angle) + dy * math.cos(angle))


def alpha(color, opacity):
    result = QColor(color)
    result.setAlphaF(clamp(opacity, 0, 1))
    return result


class Instrument:
    def __init__(self, painter, widget):
        self.p = painter
        self.widget = widget
        self.accent = widget.color
        self.ink = widget.text_color

    def pen(self, color, width=1):
        pen = QPen(QColor(color), width)
        pen.setCapStyle(Qt.PenCapStyle.RoundCap)
        pen.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
        self.p.setPen(pen)

    def rect(self, x, y, w, h, color, radius=0, border=None):
        self.p.setBrush(QColor(color))
        if border:
            self.pen(border)
        else:
            self.p.setPen(Qt.PenStyle.NoPen)
        self.p.drawRoundedRect(QRectF(x, y, w, h), radius, radius)

    def line(self, x1, y1, x2, y2, color, width=1):
        self.pen(color, width)
        self.p.drawLine(QPointF(x1, y1), QPointF(x2, y2))

    def circle(self, x, y, radius, fill=None, border=None, width=1):
        self.p.setBrush(QColor(fill) if fill else Qt.BrushStyle.NoBrush)
        if border:
            self.pen(border, width)
        else:
            self.p.setPen(Qt.PenStyle.NoPen)
        self.p.drawEllipse(QPointF(x, y), radius, radius)

    def text(self, value, x, y, w, h, size, color=None, align=Qt.AlignmentFlag.AlignLeft, bold=False,
             italic=False, fit=False):
        font = QFont(self.widget.font)
        pixels = max(1, round(size * self.widget.font_scale))
        font.setPixelSize(pixels)
        font.setItalic(italic)
        font.setWeight(QFont.Weight.Bold if bold and italic else QFont.Weight.DemiBold if bold else QFont.Weight.Medium)
        value = str(value)
        if fit:
            metrics = QFontMetricsF(font)
            text_width = max(1, metrics.horizontalAdvance(value), metrics.boundingRect(value).width())
            scale = min(1, w/text_width, h/max(1, metrics.height()))
            font.setPixelSize(max(1, int(pixels*scale)))
        self.p.setFont(font)
        self.p.setPen(QColor(color or self.ink))
        self.p.drawText(QRectF(x, y, w, h), int(align | Qt.AlignmentFlag.AlignVCenter), value)

    def title(self, label, width, x=18, y=12):
        self.text(label, x, y, width - x - 18, 25, 16, MUTED, bold=True)

    def center(self, value, x, y, w, h, size, color=None, bold=False):
        self.text(value, x, y, w, h, size, color, Qt.AlignmentFlag.AlignHCenter, bold)

    def right(self, value, x, y, w, h, size, color=None, bold=False):
        self.text(value, x, y, w, h, size, color, Qt.AlignmentFlag.AlignRight, bold)

    def arc(self, cx, cy, radius, start, span, color, width):
        self.p.setBrush(Qt.BrushStyle.NoBrush)
        self.pen(color, width)
        self.p.drawArc(QRectF(cx-radius, cy-radius, radius*2, radius*2), round(-start*16), round(-span*16))

    def panel(self, width, height):
        if not self.widget.panel:
            return
        color = QColor(self.widget.background)
        gradient = QLinearGradient(0, 0, width, height)
        gradient.setColorAt(0, alpha(color.lighter(138), self.widget.panel_opacity))
        gradient.setColorAt(1, alpha(color, self.widget.panel_opacity))
        self.p.setBrush(gradient)
        self.pen(alpha(self.accent, .33), 1.5)
        self.p.drawRoundedRect(QRectF(1, 1, width - 2, height - 2), 20, 20)
        self.rect(17, 15, 4, 17, self.accent, 2)

    def bar(self, label, value, maximum, x, y, w, color=None, suffix="%"):
        self.text(label, x, y, w*.64, 21, 14, MUTED)
        self.right(number(value, 1) + (suffix if value is not None else ""), x, y, w, 21, 17, self.ink, True)
        self.rect(x, y+25, w, 8, TRACK, 4)
        if value is not None and value > 0:
            self.rect(x, y+25, w*clamp(value/maximum, 0, 1), 8, color or self.accent, 4)

    def segments(self, rpm, x, y, w, h, count=48):
        maximum, redline = self.widget.maximum, self.widget.redline
        step = w / count
        for i in range(count):
            top = y + h*.28*(1 - min(i/(count*.25), 1))
            left = x + i*step
            red = i*maximum/count >= redline
            path = QPainterPath(QPointF(left+step*.18, top))
            path.lineTo(left+step-1, top)
            path.lineTo(left+step*.8-1, y+h)
            path.lineTo(left, y+h)
            path.closeSubpath()
            self.p.fillPath(path, QColor("#61323f" if red else TRACK))
            if rpm is not None:
                fraction = clamp(rpm/maximum*count-i, 0, 1)
                if fraction > 0:
                    self.p.save()
                    self.p.setClipRect(QRectF(left, top, step*fraction, y+h-top), Qt.ClipOperation.IntersectClip)
                    self.p.fillPath(path, QColor(RED if red else self.accent))
                    self.p.restore()

    def rpm(self, f):
        self.title("    ENGINE SPEED", 320)
        cx, cy, radius = 160, 165, 121
        sweep = 270
        self.arc(cx, cy, radius, 135, sweep, TRACK, 12)
        red_start = sweep*self.widget.redline/self.widget.maximum
        self.arc(cx, cy, radius, 135+red_start, sweep-red_start, "#61323f", 12)
        if f.rpm is not None and f.rpm > 0:
            fill = sweep*clamp(f.rpm/self.widget.maximum, 0, 1)
            self.arc(cx, cy, radius, 135, min(fill, red_start), self.accent, 12)
            if fill > red_start:
                self.arc(cx, cy, radius, 135+red_start, fill-red_start, RED, 12)
        for i in range(13):
            a = math.radians(135+sweep*i/12)
            red = i*self.widget.maximum/12 >= self.widget.redline
            self.line(cx+103*math.cos(a), cy+103*math.sin(a),
                      cx+113*math.cos(a), cy+113*math.sin(a), RED if red else MUTED, 1.6)
            if i % 3 == 0:
                self.center(f"{i*self.widget.maximum/12000:g}", cx+88*math.cos(a)-15,
                            cy+88*math.sin(a)-10, 30, 20, 14, MUTED)
        if f.rpm is not None:
            a = math.radians(135+sweep*clamp(f.rpm/self.widget.maximum, 0, 1))
            self.line(cx, cy, cx+103*math.cos(a), cy+103*math.sin(a), RED if f.rpm >= self.widget.redline else self.accent, 4)
            self.circle(cx, cy, 7, self.ink)
        self.center(number(f.rpm), 40, 229, 240, 56, 49, RED if (f.rpm or 0) >= self.widget.redline else self.ink, True)
        self.center("r/min", 80, 282, 160, 22, 16, MUTED)

    def rpm_bar(self, f):
        self.title("    ENGINE SPEED", 480)
        self.right(number(f.rpm) + " RPM", 190, 10, 270, 32, 24,
                   RED if (f.rpm or 0) >= self.widget.redline else self.accent, True)
        self.segments(f.rpm, 20, 50, 440, 61)
        for i in range(0, 5):
            self.center(f"{self.widget.maximum*i/4000:g}k", 20+440*i/4-19, 115, 38, 21, 14, MUTED)

    def speed(self, f):
        speed, source = f.speed(self.widget.source)
        self.title("    " + source, 300)
        self.center(number(speed), 12, 42, 276, 116, 94, self.ink, True)
        self.center("km/h", 30, 145, 240, 32, 19, self.accent)
        self.rect(26, 192, 248, 8, TRACK, 4)
        if speed is not None and speed > 0:
            self.rect(26, 192, 248*clamp(speed/200, 0, 1), 8, self.accent, 4)

    def gear(self, f):
        self.title("    GEAR", 190)
        gear = f.display_gear
        self.center(gear_text(gear), 8, 34, 174, 115, 100, GREEN if gear == 0 else self.ink, True)
        state = "NEUTRAL" if gear == 0 else "ENGAGED" if gear in range(1, 7) else "SHIFTING" if f.gear == 7 else "UNAVAILABLE"
        self.center(state, 10, 151, 170, 23, 16, MUTED)

    def lean(self, f):
        self.title("    LEAN ANGLE", 300)
        self.arc(150, 136, 88, 195, 150, TRACK, 8)
        self.line(150, 42, 150, 51, MUTED, 2)
        for sign in (-1, 1):
            a = math.radians(270+sign*50)
            self.line(150+80*math.cos(a), 136+80*math.sin(a),
                      150+93*math.cos(a), 136+93*math.sin(a), MUTED, 2)
        if f.roll is not None:
            a = clamp(f.roll, -65, 65)*75/65
            self.arc(150, 136, 88, 270, a, self.accent, 8)
            angle = math.radians(270+a)
            self.circle(150+88*math.cos(angle), 136+88*math.sin(angle), 5, self.ink)
        self.center(number(abs(f.roll) if f.roll is not None else None, 1) + "°", 15, 93, 270, 68, 51, self.ink, True)
        direction = "RIGHT" if (f.roll or 0) > .5 else "LEFT" if (f.roll or 0) < -.5 else "UPRIGHT" if f.roll is not None else "NO ATTITUDE"
        self.center(direction, 15, 164, 270, 28, 17, self.accent)

    def horizon(self, f):
        self.title("    ATTITUDE", 300)
        cx, cy, r = 150, 148, 105
        path = QPainterPath()
        path.addEllipse(QPointF(cx, cy), r, r)
        self.p.save()
        self.p.setClipPath(path, Qt.ClipOperation.IntersectClip)
        self.p.translate(cx, cy)
        self.p.rotate(-(f.roll or 0))
        offset = clamp((f.pitch or 0)*2, -95, 95)
        self.rect(-300, -300, 600, 300+offset, "#234a70")
        self.rect(-300, offset, 600, 300-offset, "#755136")
        self.line(-300, offset, 300, offset, "#e5f4ff", 3)
        for tick in (-20, -10, 10, 20):
            y = offset-tick*3
            self.line(-20, y, 20, y, "#c8ddeb", 1.4)
        self.p.restore()
        self.circle(cx, cy, r, border=MUTED, width=2)
        self.line(cx-50, cy, cx-12, cy, self.accent, 3)
        self.line(cx+12, cy, cx+50, cy, self.accent, 3)
        self.circle(cx, cy, 4, self.accent)
        if f.roll is None:
            self.center("NO ATTITUDE", 40, 170, 220, 30, 15, self.ink, True)
        self.center(f"ROLL {number(f.roll, 1)}°   PITCH {number(f.pitch, 1)}°", 10, 263, 280, 24, 17, self.ink)

    def decel(self, f):
        value = (f.vehicle or {}).get("decel")
        self.title("    DECEL", 220)
        for i in range(12):
            y = 247-i*16
            color = self.accent if value is not None and value >= i+.5 else TRACK
            self.rect(23, y, 48, 12, color, 3)
        for i in (0, 4, 8, 12):
            self.text(str(i), 80, 247-i*16, 38, 18, 13, MUTED)
        self.center(number(value, 1), 105, 105, 106, 63, 47, self.ink, True)
        self.center("m/s²", 105, 170, 106, 30, 17, MUTED)

    def gg(self, f):
        self.title("    G-G  /  ±1.5 g", 300)
        cx, cy, radius = 150, 146, 104
        for fraction in (1/3, 2/3, 1):
            self.circle(cx, cy, radius*fraction, border=TRACK, width=1.5)
        self.line(cx-radius, cy, cx+radius, cy, TRACK)
        self.line(cx, cy-radius, cx, cy+radius, TRACK)
        trail = f.trail or []
        for i, row in enumerate(trail):
            limit = max(1.5, math.hypot(row[1], row[2]))
            x = cx+row[2]/limit*radius
            y = cy-row[1]/limit*radius
            self.circle(x, y, 2.8, alpha(self.accent, .1+.6*(i+1)/len(trail)))
        if f.right is not None and f.forward is not None:
            limit = max(1.5, math.hypot(f.right, f.forward))
            x = cx+f.right/limit*radius
            y = cy-f.forward/limit*radius
            self.circle(x, y, 8, self.accent, self.ink, 1.5)
        self.center("ACCEL", 95, 36, 110, 19, 11, MUTED)
        self.center("BRAKE", 95, 245, 110, 19, 11, MUTED)
        self.center(f"{number(f.right, 2)} LATERAL  ·  {number(f.forward, 2)} LONG.", 9, 269, 282, 20, 13, self.ink)

    def map(self, f):
        self.text("GPS ROUTE", 30, 11, 150, 25, 16, MUTED, bold=True)
        fix = signal_value(f, "fix")
        satellites = signal_value(f, "satellites")
        latitude, longitude = signal_value(f, "latitude"), signal_value(f, "longitude")
        altitude = signal_value(f, "altitude")
        accuracy = signal_value(f, "speed_accuracy")
        fix_name = {0: "NO FIX", 1: "DR", 2: "2D", 3: "3D", 4: "GNSS/DR", 5: "TIME"}.get(fix, "—")
        valid = f.point is not None
        if fix in (2, 3, 4) and not valid:
            fix_name += " INVALID"
        self.text(f"{fix_name}  ·  {number(satellites)} SAT", 172, 11, 230, 25, 16,
                  self.accent if valid else MUTED, Qt.AlignmentFlag.AlignRight, True, fit=True)
        plot = QRectF(15, 44, 390, 181)
        self.rect(plot.x(), plot.y(), plot.width(), plot.height(), "#10232b", 12)
        if not f.ride.bounds or not f.ride.route:
            self.center("NO GPS ROUTE", plot.x(), plot.y(), plot.width(), plot.height(), 18, MUTED)
        else:
            lo_x, lo_y, hi_x, hi_y = f.ride.bounds
            scale = min((plot.width()-28)/max(hi_x-lo_x, 1e-8), (plot.height()-28)/max(hi_y-lo_y, 1e-8))
            center_x, center_y = (lo_x+hi_x)/2, (lo_y+hi_y)/2
            def point(x, y):
                return QPointF(plot.center().x()+(x-center_x)*scale, plot.center().y()+(y-center_y)*scale)

            path = QPainterPath(point(f.ride.route[0][1], f.ride.route[0][2]))
            for _, x, y in f.ride.route[1:]:
                path.lineTo(point(x, y))
            self.p.setBrush(Qt.BrushStyle.NoBrush)
            self.pen("#365764", 5)
            self.p.drawPath(path)
            if valid:
                passed = QPainterPath(point(f.ride.route[0][1], f.ride.route[0][2]))
                for t, x, y in f.ride.route[1:]:
                    if t > f.t:
                        break
                    passed.lineTo(point(x, y))
                current = point(*f.point)
                passed.lineTo(current)
                self.pen(self.accent, 4)
                self.p.drawPath(passed)
                self.circle(current.x(), current.y(), 6, self.accent, self.ink, 1.5)
        coordinates = (f"{abs(latitude):.5f}° {'N' if latitude >= 0 else 'S'}   {abs(longitude):.5f}° {'E' if longitude >= 0 else 'W'}"
                       if latitude is not None and longitude is not None else "POSITION —")
        self.center(coordinates, 16, 231, 388, 24, 15, MUTED)
        self.line(18, 258, 402, 258, TRACK, 1)
        for x, label, reading in ((18, "GPS SPEED", number(f.gps)+" km/h"),
                                  (148, "ALTITUDE", number(altitude)+" m"),
                                  (278, "VEL. ACC.", number(accuracy, 2)+" m/s")):
            self.text(label, x, 262, 120, 17, 13, MUTED)
            self.text(reading, x, 281, 120, 28, 22, self.ink, bold=True, fit=True)

    def symbols(self, f):
        """Two independent event tiles; inactive slots occupy no video pixels."""
        active = event_symbols(f)
        ink = "#000000"
        for index, name in enumerate(("starter", "wheelie")):
            if name not in active:
                continue
            x = 4+index*124
            self.rect(x, 4, 116, 80, self.accent, 12)
            self.p.save()
            self.p.translate(x+13, 7)
            if name == "starter":
                bolt = QPainterPath(QPointF(43, 3))
                for point in ((65, 3), (49, 25), (65, 25), (28, 54), (39, 32), (23, 32)):
                    bolt.lineTo(*point)
                bolt.closeSubpath()
                self.p.fillPath(bolt, QColor(ink))
            else:
                # Center the artwork's visible bounds, preserving its original alpha
                # and aspect ratio and leaving clear space above the tile label.
                source = QRectF(207, 73, 1100, 989)
                height = 54
                width = height*source.width()/source.height()
                self.p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
                self.p.drawImage(QRectF((90-width)/2, 0, width, height), wheelie_artwork(), source)
            self.p.restore()
            self.center("STARTER" if name == "starter" else "WHEELIE", x+3, 61, 110, 19, 14, ink, True)


    def throttle(self, f):
        v = f.vehicle or {}
        self.title("    THROTTLE", 320)
        self.bar("GRIP / APS", v.get("aps"), 100, 23, 55, 274)
        self.bar("VALVE / TPS", v.get("tps"), 100, 23, 109, 274, GREEN)
        self.bar("COMMANDED", v.get("command"), 100, 23, 163, 274)

    def wheelie(self, f):
        self.title("    WHEELIE", 350)
        self.text("ACTIVE" if f.wheelie else "READY" if f.pitch is not None else "UNAVAILABLE", 22, 49, 306, 44, 30,
                  self.accent if f.wheelie else MUTED, bold=True)
        self.text("PITCH", 22, 104, 100, 21, 14, MUTED)
        self.right(number(f.pitch, 1)+"°", 100, 95, 228, 35, 29, self.ink, True)
        event = f.event
        if event and not f.wheelie and f.t >= event["t"] + event.get("duration_s", 0):
            detail = event["detail"]
            self.text("LAST EVENT", 22, 135, 306, 18, 12, MUTED)
            self.text(detail, 22, 153, 306, 25, 17, self.ink)
        elif f.wheelie and event and f.t <= event["t"] + event.get("duration_s", 0) + .25:
            distance = max(0, f.ride.distance_at(f.t)-f.ride.distance_at(event["t"]))
            self.text(f"{max(0,f.t-event['t']):.2f} s  ·  {distance:.1f} m", 22, 146, 306, 29, 19, self.accent, bold=True)
        else:
            self.text("Lift detected" if f.wheelie else "No recorded lift", 22, 142, 306, 30, 16, MUTED)

    def street(self, f):
        v = f.vehicle or {}
        speed, source = f.speed(self.widget.source)
        self.title("    STREET  /  ENGINE SPEED", 750)
        self.right(number(f.rpm)+" RPM", 380, 10, 340, 32, 25, self.accent, True)
        self.segments(f.rpm, 24, 56, 702, 66)
        for i in range(5):
            self.center(f"{self.widget.maximum*i/4000:g}k", 24+702*i/4-18, 125, 36, 21, 13, MUTED)
        self.text("DECEL", 26, 151, 120, 23, 16, self.accent)
        decel = v.get("decel")
        for i in range(12):
            self.rect(27, 278-i*8, 35, 6, self.accent if decel is not None and decel >= i+.5 else TRACK, 1)
        self.center(number(decel, 1), 67, 196, 99, 50, 34, self.ink, True)
        self.center("m/s²", 67, 243, 99, 25, 15, MUTED)
        self.center(number(speed), 175, 149, 360, 116, 110, self.ink, True)
        self.center("km/h · "+source, 175, 267, 360, 27, 17, MUTED)
        self.rect(555, 155, 169, 138, "#142d38", 12)
        self.center("GEAR", 555, 161, 169, 25, 17, MUTED)
        self.center(gear_text(f.display_gear), 555, 186, 169, 91, 83, GREEN if f.display_gear == 0 else self.ink, True)
        for x, label, value in ((24, "COOLANT", number(v.get("water"))+" °C"), (202, "AIR", number(v.get("air"))+" °C"),
                                (380, "PWR", number(v.get("pwr_dash") if v.get("pwr_dash") is not None else v.get("pwr"))),
                                (558, "TCS", number(v.get("tcs")))):
            self.rect(x, 309, 168, 70, "#142d38", 8)
            self.text(label, x+12, 315, 145, 23, 14, MUTED)
            self.text(value, x+12, 339, 145, 31, 26, self.ink, bold=True)

    def temps(self, f):
        v = f.vehicle or {}
        self.title("    VEHICLE", 340)
        for x, y, label, value in ((20, 51, "COOLANT", number(v.get("water"))+" °C"),
                                   (180, 51, "AIR", number(v.get("air"))+" °C"),
                                   (20, 112, "PWR", number(v.get("pwr_dash") if v.get("pwr_dash") is not None else v.get("pwr"))),
                                   (180, 112, "TCS", number(v.get("tcs")))):
            self.text(label, x, y, 150, 19, 13, MUTED)
            self.text(value, x, y+20, 150, 36, 27, self.ink, bold=True)


def draw_widget(painter, widget, frame, canvas):
    rect = widget_rect(widget, canvas)
    width, height = widget.dimensions()
    scale = min(rect.width()/width, rect.height()/height)
    if scale <= 0 or widget.opacity <= 0 or (widget.kind == "symbols" and not event_symbols(frame)):
        return
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing)
    painter.setOpacity(widget.opacity)
    painter.translate(rect.center())
    painter.rotate(widget.rotation)
    painter.scale(scale, scale)
    painter.translate(-width/2, -height/2)
    painter.setClipRect(QRectF(0, 0, width, height), Qt.ClipOperation.IntersectClip)
    instrument = Instrument(painter, widget)
    if widget.kind == "race_hud":
        draw_gauge(painter, widget.editable_gauge(), frame)
    else:
        instrument.panel(width, height)
        if widget.kind == "custom":
            draw_gauge(painter, widget.gauge, frame)
        else:
            getattr(instrument, widget.kind)(frame)
    painter.restore()


def draw_layout(painter, widgets, ride, time_s, canvas):
    frame = ride.frame(time_s)
    for widget in widgets:
        draw_widget(painter, widget, frame, canvas)
