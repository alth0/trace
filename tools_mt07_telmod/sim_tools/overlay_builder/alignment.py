"""Screen-space snapping for the Studio and Gauge Builder editors."""
from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QPen

from render import rotation_point, widget_rect


SNAP_DISTANCE = 7  # Qt logical pixels, independent of the output resolution.
NO_GUIDES = (None, None)


def anchors(rect):
    return (rect.left(), rect.center().x(), rect.right()), (rect.top(), rect.center().y(), rect.bottom())


def alignment_rect(item, canvas):
    rect = widget_rect(item, canvas)
    corners = [rotation_point(point, rect.center(), item.rotation) for point in
               (rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight())]
    return QRectF(QPointF(min(p.x() for p in corners), min(p.y() for p in corners)),
                  QPointF(max(p.x() for p in corners), max(p.y() for p in corners)))


def targets(item, peers, canvas, text_reference):
    xs, ys = (list(axis) for axis in anchors(canvas))
    text_x, baselines = [], []
    for peer in peers:
        if peer is item or not getattr(peer, "visible", True) or peer.opacity <= 0:
            continue
        x, y = anchors(alignment_rect(peer, canvas))
        xs.extend(x)
        ys.extend(y)
        if text_reference:
            reference = text_reference(peer)
            if reference is not None:
                bounds, baseline = reference
                text_x.extend(anchors(bounds)[0])
                baselines.append(baseline)
    return xs, ys, text_x, baselines


def closest_snap(groups, lower, upper):
    """Find the nearest compatible guide that would keep geometry in bounds."""
    best = None
    for moving, reference in groups:
        for start in moving:
            for end in reference:
                delta = end - start
                if lower - 1e-8 <= delta <= upper + 1e-8 and abs(delta) <= SNAP_DISTANCE:
                    if best is None or abs(delta) < abs(best[0]):
                        best = delta, end
    return best if best is not None else (0, None)


def snap_move(item, peers, canvas, text_reference=None):
    """Snap a clamped position using rotated layer bounds and optional text anchors."""
    xs, ys, text_x, baselines = targets(item, peers, canvas, text_reference)
    x, y = anchors(alignment_rect(item, canvas))
    horizontal, vertical = [(x, xs)], [(y, ys)]
    reference = text_reference(item) if text_reference else None
    if reference is not None:
        bounds, baseline = reference
        horizontal.insert(0, (anchors(bounds)[0], text_x))
        vertical.insert(0, ((baseline,), baselines))
    dx, gx = closest_snap(horizontal, -item.x*canvas.width(), (1-item.x-item.w)*canvas.width())
    dy, gy = closest_snap(vertical, -item.y*canvas.height(), (1-item.y-item.h)*canvas.height())
    item.x = max(0, min(1-item.w, item.x + dx/canvas.width()))
    item.y = max(0, min(1-item.h, item.y + dy/canvas.height()))
    return gx, gy


def snap_resize(item, peers, canvas, minimum):
    """Snap the bottom-right handle of an unrotated, freely resized layer."""
    xs, ys, _, _ = targets(item, peers, canvas, None)
    rect = widget_rect(item, canvas)
    dx, gx = closest_snap([((rect.right(),), xs)], (minimum-item.w)*canvas.width(),
                          (1-item.x-item.w)*canvas.width())
    dy, gy = closest_snap([((rect.bottom(),), ys)], (minimum-item.h)*canvas.height(),
                          (1-item.y-item.h)*canvas.height())
    item.w = max(minimum, min(1-item.x, item.w + dx/canvas.width()))
    item.h = max(minimum, min(1-item.y, item.h + dy/canvas.height()))
    return gx, gy


def draw_guides(painter, canvas, guides):
    x, y = guides
    painter.save()
    pen = QPen(QColor("#ff73cf"), 1.5, Qt.PenStyle.DashLine)
    painter.setPen(pen)
    if x is not None:
        painter.drawLine(QPointF(x, canvas.top()), QPointF(x, canvas.bottom()))
    if y is not None:
        painter.drawLine(QPointF(canvas.left(), y), QPointF(canvas.right(), y))
    painter.restore()
