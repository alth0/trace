"""Vector rendering of custom gauge elements for both editor and export."""
import math
import operator

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QFont, QFontMetricsF, QLinearGradient, QPainter, QPainterPath, QPen

from gauge_model import CUSTOM_FORMAT, RACE_MODULES, SIGNALS, bound_value, event_visible, value_readout, value_text
from gauge_assets import draw_asset


ALIGN = {"Left": Qt.AlignmentFlag.AlignLeft, "Center": Qt.AlignmentFlag.AlignHCenter,
         "Right": Qt.AlignmentFlag.AlignRight}
COMPARE = {">=": operator.ge, "<=": operator.le, "==": operator.eq, "!=": operator.ne}


def element_rect(e, canvas):
    return QRectF(canvas.x()+e.x*canvas.width(), canvas.y()+e.y*canvas.height(),
                  e.w*canvas.width(), e.h*canvas.height())


def fraction(e, value):
    return max(0, min(1, (value-e.minimum)/(e.maximum-e.minimum)))


def rgba(color, opacity=1):
    result = QColor(color)
    result.setAlphaF(opacity)
    return result


def pen(color, width):
    result = QPen(QColor(color), width)
    result.setCapStyle(Qt.PenCapStyle.RoundCap)
    result.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
    return result


def fitted_font(e, value, rect, size=None):
    font = QFont(e.font)
    pixels = e.font_size if size is None else size
    font.setPixelSize(max(1, int(pixels)))
    font.setWeight(QFont.Weight.Bold if e.bold else QFont.Weight.Normal)
    font.setItalic(e.italic)
    metrics = QFontMetricsF(font)
    lines = str(value).split("\n")
    width = max((metrics.horizontalAdvance(line) for line in lines), default=0)
    scale = min(1, rect.width()/max(1, width), rect.height()/max(1, metrics.lineSpacing()*len(lines)))
    font.setPixelSize(max(1, int(pixels*scale)))
    return font


def text(p, e, value, rect, size=None, align=None, color=None):
    p.setFont(fitted_font(e, value, rect, size))
    p.setPen(QColor(color or e.text_color))
    p.drawText(rect, int((align or ALIGN[e.align]) | Qt.AlignmentFlag.AlignVCenter), str(value))


def rich_lines(runs):
    lines = [[]]
    for value, color, end in runs:
        parts = value.split("\n")
        for i, part in enumerate(parts):
            if i:
                lines.append([])
            if part:
                lines[-1].append((part, color, end))
    return lines


def rich_layout(e, runs, rect):
    lines = rich_lines(runs)
    font = fitted_font(e, "".join(run[0] for run in runs), rect)
    metrics = QFontMetricsF(font)
    widths = [sum(metrics.horizontalAdvance(run[0]) for run in line) for line in lines]
    if max(widths, default=0) > rect.width():
        font.setPixelSize(max(1, int(font.pixelSize()*rect.width()/max(widths))))
        metrics = QFontMetricsF(font)
        widths = [sum(metrics.horizontalAdvance(run[0]) for run in line) for line in lines]
    return lines, font, metrics, widths


def line_left(align, rect, width):
    if align == "Right":
        return rect.right()-width
    if align == "Center":
        return rect.center().x()-width/2
    return rect.left()


def rich_first_baseline(rect, metrics, count):
    return rect.center().y()-(metrics.height()+(count-1)*metrics.lineSpacing())/2+metrics.ascent()


def rich_uniform(runs):
    colors = {(color, end) for value, color, end in runs if value}
    return len(colors) <= 1 and not any(end is not None for _, end in colors)


def draw_rich_text(p, e, runs, rect):
    if rich_uniform(runs):
        color = next((color for value, color, _ in runs if value), e.text_color)
        text(p, e, "".join(run[0] for run in runs), rect, color=color)
        return
    lines, font, metrics, widths = rich_layout(e, runs, rect)
    p.setFont(font)
    baseline = rich_first_baseline(rect, metrics, len(lines))
    for line, width in zip(lines, widths):
        x = line_left(e.align, rect, width)
        for value, color, end in line:
            advance = metrics.horizontalAdvance(value)
            if end is None:
                p.setPen(QColor(color))
                p.drawText(QPointF(x, baseline), value)
            else:
                path = QPainterPath()
                path.addText(QPointF(x, baseline), font, value)
                gradient = QLinearGradient(x, baseline, x+max(1, advance), baseline)
                gradient.setColorAt(0, QColor(color))
                gradient.setColorAt(1, QColor(end))
                p.fillPath(path, gradient)
            x += advance
        baseline += metrics.lineSpacing()


def multi_text_color(e, frame):
    value = bound_value(e.multi_text.inputs[0], frame)
    return e.warning_color if e.warning and value is not None and value >= e.threshold else e.text_color


def shape_path(e, rect):
    path = QPainterPath()
    if e.shape == "Ellipse":
        path.addEllipse(rect)
    elif e.shape == "Rectangle":
        path.addRect(rect)
    else:
        path.addRoundedRect(rect, min(e.corner, rect.width()/2), min(e.corner, rect.height()/2))
    return path


def shape(p, e, rect, color=None):
    inset = e.stroke/2 if e.stroke else 0
    bounds = rect.adjusted(inset, inset, -inset, -inset)
    if bounds.isEmpty():
        return
    path = shape_path(e, bounds)
    p.fillPath(path, rgba(color or e.color, e.fill_opacity))
    if e.stroke > 0:
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(pen(e.border_color, e.stroke))
        p.drawPath(path)


def bar(p, e, rect, value):
    vertical = e.orientation == "Vertical"
    length = rect.height() if vertical else rect.width()
    thickness = rect.width() if vertical else rect.height()
    shape = QPainterPath()
    step = length/e.segments
    gap = min(step*.18, 3) if e.segments > 1 else 0
    for i in range(e.segments):
        bounds = (QRectF(0, length-(i+1)*step, thickness, step-gap) if vertical
                  else QRectF(i*step, 0, step-gap, thickness))
        shape.addRoundedRect(bounds, min(e.corner, bounds.width()/2), min(e.corner, bounds.height()/2))
    p.fillPath(shape, QColor(e.track_color))
    threshold = fraction(e, e.threshold)*length if e.warning else length
    p.save()
    p.setClipPath(shape, Qt.ClipOperation.IntersectClip)
    def paint(start, end, color):
        if end <= start:
            return
        bounds = QRectF(0, length-end, thickness, end-start) if vertical else QRectF(start, 0, end-start, thickness)
        p.fillRect(bounds, QColor(color))
    if e.warning:
        paint(threshold, length, rgba(e.warning_color, .30))
    if value is not None:
        filled = fraction(e, value)*length
        paint(0, min(filled, threshold), e.color)
        paint(threshold, filled, e.warning_color)
    p.restore()


def arc(p, e, rect, value):
    center = rect.center()
    margin = max(4, e.stroke/2+3)
    if e.tick_labels:
        margin += min(e.font_size, min(rect.width(), rect.height())*.11)
    radius = min(rect.width(), rect.height())/2-margin
    if radius <= 1:
        return
    bounds = QRectF(center.x()-radius, center.y()-radius, radius*2, radius*2)
    def segment(start, sweep, color, width):
        if abs(sweep) < .001:
            return
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(pen(color, width))
        p.drawArc(bounds, round(-start*16), round(-sweep*16))
    width = min(max(1, e.stroke), radius)
    step = e.sweep/max(1, e.ticks-1)
    segment(e.start_angle, e.sweep, e.track_color, width)
    if value is not None:
        fill = fraction(e, value)
        limit = fraction(e, e.threshold) if e.warning else 1
        segment(e.start_angle, min(fill, limit)*e.sweep, e.color, width)
        if fill > limit:
            segment(e.start_angle+limit*e.sweep, (fill-limit)*e.sweep, e.warning_color, width)
    if e.ticks > 1:
        for i in range(e.ticks):
            angle = math.radians(e.start_angle+i*step)
            dx, dy = math.cos(angle), math.sin(angle)
            p.setPen(pen(e.text_color, max(1, width*.13)))
            p.drawLine(center+QPointF(dx*(radius-width*.65), dy*(radius-width*.65)),
                       center+QPointF(dx*(radius+width*.65), dy*(radius+width*.65)))
            if e.tick_labels:
                tick = e.minimum+(e.maximum-e.minimum)*i/(e.ticks-1)
                size = min(e.font_size, max(9, radius*.16))
                point = center+QPointF(dx*(radius+width*.75+size*.7), dy*(radius+width*.75+size*.7))
                text(p, e, f"{tick:g}", QRectF(point.x()-size*2, point.y()-size*.65, size*4, size*1.3),
                     size, Qt.AlignmentFlag.AlignHCenter)
    if value is not None and e.kind == "dial":
        angle = math.radians(e.start_angle+e.sweep*fraction(e, value))
        color = e.warning_color if e.warning and value >= e.threshold else e.color
        p.setPen(pen(color, max(2, width*.35)))
        p.drawLine(center, center+QPointF(math.cos(angle)*radius*.84, math.sin(angle)*radius*.84))
        p.setPen(Qt.PenStyle.NoPen)
        p.setBrush(QColor(e.text_color))
        p.drawEllipse(center, max(3, width*.55), max(3, width*.55))


def race_module(p, e, frame, rect):
    """Render one self-contained Race HUD section in its native geometry."""
    role = e.module
    _, (left, top, width, height), base_font = RACE_MODULES[role]
    scale = min(rect.width()/width, rect.height()/height)
    if scale <= 0:
        return
    p.save()
    p.translate(rect.center())
    p.scale(scale, scale)
    p.translate(-left-width/2, -top-height/2)
    accent, ink = e.color, e.text_color
    value = bound_value(e, frame) if role != "chassis" else None
    warning = e.warning and value is not None and value >= e.threshold
    value_color = e.warning_color if warning else ink
    font_ratio = e.font_size/base_font

    def polygon(points):
        path = QPainterPath(QPointF(*points[0]))
        for x, y in points[1:]:
            path.lineTo(x, y)
        path.closeSubpath()
        return path

    def line(x1, y1, x2, y2, color, width=1):
        p.setPen(pen(color, width))
        p.drawLine(QPointF(x1, y1), QPointF(x2, y2))

    def hud_text(value, x, y, w, h, size, color=None, align=Qt.AlignmentFlag.AlignLeft):
        text(p, e, value, QRectF(x, y, w, h), size*font_ratio, align, color or ink)

    def arc(cx, cy, radius, start, span, color, width):
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(pen(color, max(1, width)))
        p.drawArc(QRectF(cx-radius, cy-radius, radius*2, radius*2), round(-start*16), round(-span*16))

    def meter(x, y, w, h):
        segments = QPainterPath()
        step = w/e.segments
        bevel = min(7, step*.22)
        for i in range(e.segments):
            segment_x = x+i*step
            end = segment_x+step-(2 if e.segments > 1 else 0)
            segments.addPath(polygon([(segment_x+bevel, y), (end, y),
                                      (end-bevel, y+h), (segment_x, y+h)]))
        p.fillPath(segments, rgba(e.track_color, .9))
        if value is not None:
            fill = w*fraction(e, value)
            threshold = w*fraction(e, e.threshold) if e.warning else w
            p.save()
            p.setClipPath(segments, Qt.ClipOperation.IntersectClip)
            if fill > 0:
                p.fillRect(QRectF(x, y, min(fill, threshold), h), QColor(accent))
            if fill > threshold:
                p.fillRect(QRectF(x+threshold, y, fill-threshold, h), QColor(e.warning_color))
            p.restore()
        if e.stroke:
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.setPen(pen(rgba(e.border_color, .7), e.stroke))
            p.drawPath(segments)

    if role == "chassis":
        chassis = polygon([(12, 275), (41, 46), (69, 20), (237, 20), (255, 7),
                           (1365, 7), (1391, 31), (1375, 227), (1391, 250),
                           (1385, 291), (1363, 312), (35, 312)])
        background = QColor(e.track_color)
        gradient = QLinearGradient(0, 0, 1400, 320)
        gradient.setColorAt(0, rgba(background.lighter(145), e.fill_opacity))
        gradient.setColorAt(.55, rgba(background, e.fill_opacity))
        gradient.setColorAt(1, rgba(background.darker(110), e.fill_opacity))
        p.setBrush(gradient)
        p.setPen(pen(rgba(e.border_color, .2), e.stroke) if e.stroke else Qt.PenStyle.NoPen)
        p.drawPath(chassis)
        gear_panel = polygon([(44, 49), (72, 26), (240, 26), (201, 305),
                              (40, 305), (19, 276)])
        p.fillPath(gear_panel, rgba(background.lighter(155), e.fill_opacity*.42))
        line(45, 50, 72, 26, accent, 4)
        line(72, 26, 155, 26, accent, 4)
        line(45, 50, 20, 253, accent, 3)
        line(1333, 306, 1361, 306, accent, 3)
        line(1361, 306, 1380, 286, accent, 3)
        line(1380, 286, 1384, 259, accent, 3)

    elif role == "rpm_strip":
        x, y, w, h = 270, 56, 1098, 31
        step = w/e.segments
        bevel = min(9, step*.24)
        segments = QPainterPath()
        for i in range(e.segments):
            start = x+i*step
            end = start+step-2
            segments.addPath(polygon([(start+bevel, y), (end, y),
                                      (end-bevel, y+h), (start, y+h)]))
        p.fillPath(segments, QColor(e.track_color))
        if value is not None:
            fill = w*fraction(e, value)
            red_from = w*fraction(e, e.threshold) if e.warning else w
            p.save()
            p.setClipPath(segments, Qt.ClipOperation.IntersectClip)
            if fill > 0:
                p.fillRect(QRectF(x, y, min(fill, red_from), h), QColor(accent))
            if fill > red_from:
                p.fillRect(QRectF(x+red_from, y, fill-red_from, h), QColor(e.warning_color))
            p.restore()
            position = x+fill
            line(position+3, y-8, position-3, y+h+8, value_color, max(1, e.stroke))
        if e.ticks > 1:
            for i in range(e.ticks):
                part = i/(e.ticks-1)
                tick = x+w*part
                label_x = max(230, min(tick-34, 1332))
                if e.tick_labels:
                    number = (e.minimum+(e.maximum-e.minimum)*part)*e.tick_scale
                    hud_text(f"{number:g}", label_x, 10, 68, 32, 29, ink, Qt.AlignmentFlag.AlignHCenter)
                line(tick, 43, tick-1, 50, "#a0b7c8", 1.5)

    elif role == "gear":
        hud_text(e.text, 36, 34, 178, 39, 31, ink, Qt.AlignmentFlag.AlignHCenter)
        line(48, 80, 207, 80, accent, 3)
        fmt = SIGNALS[e.signal].format if e.value_format == "Auto" else e.value_format
        is_gear = fmt == "Gear"
        reading = "—" if is_gear and value == 7 else value_readout(e, value, frame)
        hud_text(reading, 25, 82, 185, 206, 185,
                 "#65f5a1" if is_gear and value == 0 else value_color, Qt.AlignmentFlag.AlignHCenter)
        shift_expired = e.signal in ("gear", "display_gear") and frame.gear == 7 and value is None
        subtitle = "SHIFTING" if is_gear and (value == 7 or shift_expired) else e.suffix
        if subtitle:
            hud_text(subtitle, 35, 280, 150, 21, 17, "#a0b7c8", Qt.AlignmentFlag.AlignHCenter)

    elif role == "speed":
        hud_text(value_readout(e, value, frame),
                 257, 106, 255, 132, 116, value_color, Qt.AlignmentFlag.AlignRight)
        hud_text(e.suffix.strip(), 520, 165, 126, 40, 36)
        if e.text:
            source = e.text
        elif e.signal == "speed":
            source = frame.speed("Auto")[1]
        else:
            source = {"front": "FRONT WHEEL", "rear": "REAR WHEEL", "gps_speed": "GPS"}.get(
                e.signal, SIGNALS[e.signal].label.split("·")[-1].strip().upper())
        hud_text(source if value is not None else "UNAVAILABLE", 522, 206, 135, 23, 16, "#a0b7c8")
        line(670, 118, 650, 230, accent, 2)

    elif role == "rpm_readout":
        hud_text(value_readout(e, value, frame),
                 690, 106, 293, 132, 108, value_color, Qt.AlignmentFlag.AlignRight)
        hud_text(e.suffix.strip(), 998, 165, 85, 40, 35)
        if e.text:
            hud_text(e.text, 998, 206, 85, 23, 16, "#a0b7c8")
        line(1102, 118, 1082, 230, accent, 2)

    elif role == "lean":
        cx, cy, radius = 1240, 201, 80
        arc(cx, cy, radius, e.start_angle, e.sweep, e.track_color, e.stroke)
        if e.ticks > 1:
            for i in range(e.ticks):
                angle = math.radians(e.start_angle+e.sweep*i/(e.ticks-1))
                line(cx+75*math.cos(angle), cy+75*math.sin(angle),
                     cx+85*math.cos(angle), cy+85*math.sin(angle), "#a0b7c8", 1.5)
        if value is not None:
            center = fraction(e, 0)
            start = e.start_angle+e.sweep*center
            sweep = (fraction(e, value)-center)*e.sweep
            arc(cx, cy, radius, start, sweep, e.warning_color if warning else accent, e.stroke)
            angle = math.radians(start+sweep)
            line(cx+72*math.cos(angle), cy+72*math.sin(angle),
                 cx+90*math.cos(angle), cy+90*math.sin(angle), ink, 3)
        signed_attitude = e.signal in ("roll", "pitch")
        display_value = abs(value) if value is not None and signed_attitude and e.value_format != CUSTOM_FORMAT else value
        reading = value_readout(e, display_value, frame)
        hud_text(reading+e.suffix if value is not None and reading else reading, 1130, 150, 220, 65, 66,
                 value_color, Qt.AlignmentFlag.AlignHCenter)
        if value is None:
            caption = "NO ATTITUDE" if signed_attitude else "UNAVAILABLE"
        elif e.text:
            caption = e.text
        elif e.signal == "roll":
            caption = "RIGHT" if value > .5 else "LEFT" if value < -.5 else "UPRIGHT"
        elif e.signal == "pitch":
            caption = "NOSE UP" if value > .5 else "NOSE DOWN" if value < -.5 else "LEVEL"
        else:
            caption = SIGNALS[e.signal].label.split("·")[-1].strip().upper()
        hud_text(caption, 1130, 216, 220, 24, 23, accent if value is not None else "#a0b7c8",
                 Qt.AlignmentFlag.AlignHCenter)

    elif role == "throttle":
        hud_text(e.text, 248, 255, 154, 43, 26)
        reading = value_readout(e, value, frame)
        hud_text(reading+e.suffix if value is not None and reading else reading, 407, 255, 80, 43, 30, value_color)
        meter(497, 265, 266, 21)
        line(784, 253, 773, 300, accent, 2)

    elif role == "decel":
        hud_text(e.text, 795, 255, 103, 43, 27)
        reading = value_readout(e, value, frame)
        hud_text(reading+e.suffix if value is not None and reading else reading, 903, 255, 189, 43, 29, value_color)
        meter(1106, 265, 260, 21)
    p.restore()



def text_alignment(e, frame, gauge, canvas):
    '''Logical text edges and baseline, measured with the same fitted font as rendering.'''
    if e.kind not in ("label", "value", "multi_text") or e.rotation != 0:
        return None
    runs = None
    if e.kind == "multi_text":
        runs = e.multi_text.styled_runs(frame, multi_text_color(e, frame))
        value = "".join(run[0] for run in runs)
    else:
        value = e.text if e.kind == "label" else value_text(e, bound_value(e, frame), frame)
    if not value or "\n" in value:
        return None
    native = element_rect(e, QRectF(0, 0, gauge.width, gauge.height))
    if runs is not None and not rich_uniform(runs):
        lines, _, metrics, widths = rich_layout(e, runs, native)
        baseline = rich_first_baseline(native, metrics, len(lines))
        bounds = QRectF(line_left(e.align, native, widths[0]), baseline-metrics.ascent(), widths[0], metrics.height())
    else:
        metrics = QFontMetricsF(fitted_font(e, value, native))
        flags = int(ALIGN[e.align] | Qt.AlignmentFlag.AlignVCenter)
        bounds = metrics.boundingRect(native, flags, value)
    sx, sy = canvas.width()/gauge.width, canvas.height()/gauge.height
    return (QRectF(canvas.x()+bounds.x()*sx, canvas.y()+bounds.y()*sy,
                   bounds.width()*sx, bounds.height()*sy),
            canvas.y()+(bounds.top()+metrics.ascent())*sy)


def draw_element(p, e, frame, canvas, preview_inactive=False):
    bounds = element_rect(e, canvas)
    if bounds.isEmpty() or e.opacity <= 0 or not e.visible or (not preview_inactive and not event_visible(e, frame)):
        return
    p.save()
    p.setOpacity(p.opacity()*e.opacity)
    p.translate(bounds.center())
    p.rotate(e.rotation)
    p.translate(-bounds.width()/2, -bounds.height()/2)
    rect = QRectF(0, 0, bounds.width(), bounds.height())
    p.setClipRect(rect, Qt.ClipOperation.IntersectClip)
    if e.kind == "race_module":
        race_module(p, e, frame, rect)
    elif e.kind == "label":
        text(p, e, e.text, rect)
    elif e.kind == "value":
        value = bound_value(e, frame)
        color = e.warning_color if e.warning and value is not None and value >= e.threshold else e.text_color
        text(p, e, value_text(e, value, frame), rect, color=color)
    elif e.kind == "multi_text":
        runs = e.multi_text.styled_runs(frame, multi_text_color(e, frame))
        draw_rich_text(p, e, runs, rect)
    elif e.kind == "image":
        draw_asset(p, e.image_asset, rect, e.image_fit)
    elif e.kind == "bar":
        bar(p, e, rect, bound_value(e, frame))
    elif e.kind in ("arc", "dial"):
        arc(p, e, rect, bound_value(e, frame))
    elif e.kind == "indicator":
        value = bound_value(e, frame)
        active = value is not None and COMPARE[e.condition](value, e.threshold)
        shape(p, e, rect, e.color if active else e.track_color)
        if e.text or e.suffix:
            text(p, e, "—" if value is None else e.text if active else e.suffix, rect)
    elif e.kind == "shape":
        shape(p, e, rect)
    elif e.kind == "line":
        p.setPen(pen(e.color, max(1, e.stroke)))
        if e.orientation == "Vertical":
            p.drawLine(QPointF(rect.center().x(), 0), QPointF(rect.center().x(), rect.height()))
        else:
            p.drawLine(QPointF(0, rect.center().y()), QPointF(rect.width(), rect.center().y()))
    p.restore()


def draw_gauge(p, definition, frame, preview_inactive=False):
    canvas = QRectF(0, 0, definition.width, definition.height)
    p.save()
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    p.setRenderHint(QPainter.RenderHint.TextAntialiasing)
    p.setClipRect(canvas, Qt.ClipOperation.IntersectClip)
    for element in definition.elements:
        draw_element(p, element, frame, canvas, preview_inactive)
    p.restore()
