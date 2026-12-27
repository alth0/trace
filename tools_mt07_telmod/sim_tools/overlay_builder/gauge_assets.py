"""Portable embedded image assets, decoded independently in each rendering thread."""
import base64
from collections import OrderedDict
from pathlib import Path
import re
from threading import local
from xml.etree import ElementTree

from PySide6.QtCore import QByteArray, QBuffer, QIODevice, QRectF, Qt
from PySide6.QtGui import QImageReader, QPainter
from PySide6.QtSvg import QSvgRenderer

from gauge_model import ImageAsset, MAX_IMAGE_BYTES


_thread = local()


def svg_renderer(raw):
    # Keep embedded layouts self-contained. SVG assets may reference their own
    # definitions or inline image data, but cannot refer to other files or URLs.
    if b"<!DOCTYPE" in raw.upper():
        raise ValueError("Use a self-contained SVG without a document type declaration")
    try:
        tree = ElementTree.fromstring(raw)
    except ElementTree.ParseError as error:
        raise ValueError("Invalid SVG document") from error
    for node in tree.iter():
        for key, value in node.attrib.items():
            if key.rsplit("}", 1)[-1] in ("href", "src") and not value.strip().startswith(("#", "data:")):
                raise ValueError("Embed external SVG resources before importing")
        css = " ".join(node.attrib.values()) + " " + (node.text or "")
        for url in re.findall(r"url\(\s*['\"]?([^)'\"]+)", css, re.IGNORECASE):
            if not url.strip().startswith(("#", "data:")):
                raise ValueError("Embed external SVG resources before importing")
        if "@import" in css.lower():
            raise ValueError("Embed SVG styles before importing")
    renderer = QSvgRenderer(QByteArray(raw))
    if not renderer.isValid():
        raise ValueError("Qt could not render this SVG")
    # Static artwork only; animated SVGs have wall-clock dependent rendering.
    renderer.setAnimationEnabled(False)
    size = renderer.viewBoxF().size()
    if size.isEmpty():
        size = renderer.defaultSize()
    if size.isEmpty():
        raise ValueError("SVG has no usable dimensions")
    return renderer, size.width(), size.height()


def raster_image(raw):
    buffer = QBuffer()
    buffer.setData(QByteArray(raw))
    buffer.open(QIODevice.OpenModeFlag.ReadOnly)
    reader = QImageReader(buffer)
    reader.setDecideFormatFromContent(True)
    reader.setAutoTransform(True)
    if bytes(reader.format()).lower() not in (b"png", b"jpeg", b"jpg", b"webp", b"bmp", b"gif"):
        raise ValueError("Choose a supported raster image or a self-contained .svg file")
    size = reader.size()
    if not size.isValid() or size.width()*size.height() > 32_000_000:
        raise ValueError("Image has invalid dimensions or exceeds 32 megapixels")
    image = reader.read()
    if image.isNull():
        raise ValueError("Could not decode image: " + reader.errorString())
    return image, image.width(), image.height()


def decode(asset):
    # Each worker creates its own SVG QObject and raster cache. SVG remains vector
    # artwork at the final output size, including 4K exports.
    cache = getattr(_thread, "cache", None)
    if cache is None:
        cache = _thread.cache = OrderedDict()
    key = (asset.kind, asset.data)
    if key not in cache:
        raw = asset.bytes()
        cache[key] = svg_renderer(raw) if asset.kind == "svg" else raster_image(raw)
        if len(cache) > 8:
            cache.popitem(last=False)
    cache.move_to_end(key)
    return cache[key]


def import_image(path):
    path = Path(path)
    if path.stat().st_size > MAX_IMAGE_BYTES:
        raise ValueError("Image exceeds the 16 MiB embedded asset limit")
    raw = path.read_bytes()
    asset = ImageAsset(path.name, "svg" if path.suffix.lower() == ".svg" else "raster",
                       base64.b64encode(raw).decode("ascii"))
    decode(asset)
    return asset


def draw_asset(painter, asset, rect, fit):
    if not asset:
        return
    try:
        image, width, height = decode(asset)
    except ValueError:
        return
    target = rect
    if fit != "Stretch":
        scale = (min if fit == "Contain" else max)(rect.width()/width, rect.height()/height)
        w, h = width*scale, height*scale
        target = QRectF(rect.center().x()-w/2, rect.center().y()-h/2, w, h)
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
    painter.setClipRect(rect, Qt.ClipOperation.IntersectClip)
    if asset.kind == "svg":
        image.render(painter, target)
    else:
        painter.drawImage(target, image)
    painter.restore()
