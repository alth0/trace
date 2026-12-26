"""MT-07 video overlay studio."""
import argparse
import os
from copy import deepcopy
from dataclasses import asdict
from pathlib import Path
import sys
import threading

if not getattr(sys, "frozen", False):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PySide6.QtCore import QElapsedTimer, QPointF, QRectF, QSignalBlocker, QThread, QTimer, QUrl, Qt, Signal
from PySide6.QtGui import QColor, QFont, QFontDatabase, QImage, QPainter, QPen
from PySide6.QtMultimedia import QAudioOutput, QMediaPlayer, QVideoSink
from PySide6.QtWidgets import (
    QApplication, QCheckBox, QColorDialog, QComboBox, QDialog, QDialogButtonBox,
    QDoubleSpinBox, QFileDialog, QFormLayout, QFrame, QGridLayout, QHBoxLayout, QLabel,
    QListWidget, QMainWindow, QMessageBox, QProgressDialog, QPushButton, QScrollArea,
    QSizePolicy, QSlider, QSpinBox, QSplitter, QTabWidget, QVBoxLayout, QWidget,
)

from model import Ride, SPEED_SOURCES, WIDGETS, Widget, load_layout, preset, save_layout
from gauge_builder import GaugeBuilder
from alignment import NO_GUIDES, draw_guides, snap_move, snap_resize
from gauge_model import GaugeDefinition, RACE_MODULES
from render import clamp, draw_layout, rotation_point, widget_rect
from video_export import ExportSettings, RESOLUTIONS, export_video
from video_encoders import (BACKENDS, BACKEND_LABELS, CODEC_LABELS, encoder_label, probe_encoder)


STYLE = """
QWidget { background: #101923; color: #e8f3fa; font-family: 'Segoe UI'; font-size: 13px; }
QMainWindow, QDialog { background: #101923; }
QFrame#sidebar, QFrame#inspector, QFrame#header { background: #131f2a; border: 1px solid #293b4a; border-radius: 9px; }
QLabel { background: transparent; }
QLabel#brand { font-family: 'Bahnschrift'; font-size: 26px; font-weight: 700; color: #58f0ca; }
QLabel#section { font-size: 13px; font-weight: 700; color: #e8f3fa; }
QLabel#muted { color: #98aebe; font-size: 12px; }
QPushButton { background: #233443; border: 1px solid #3a5261; border-radius: 6px; padding: 8px 10px; font-weight: 500; }
QPushButton:hover { background: #2e4655; border-color: #58f0ca; }
QPushButton:pressed { background: #385868; }
QPushButton:disabled { background: #1b2832; color: #657784; border-color: #283945; }
QPushButton#primary { background: #58f0ca; color: #092520; font-weight: 700; border-color: #58f0ca; }
QPushButton#widget { padding: 9px 5px; background: #1a2c39; text-align: left; }
QListWidget, QComboBox, QSpinBox, QDoubleSpinBox, QLineEdit { background: #0c151e; border: 1px solid #344956; border-radius: 5px; padding: 5px; selection-background-color: #23594f; }
QListWidget::item { padding: 7px; border-radius: 3px; }
QListWidget::item:selected { background: #214e4a; color: #8af7da; }
QTabWidget::pane { border: 1px solid #293b4a; border-radius: 6px; }
QTabBar::tab { background: #172630; color: #9db2c1; padding: 9px 18px; border: 1px solid #293b4a; border-radius: 5px; }
QTabBar::tab:selected { background: #214e4a; color: #9ef9df; font-weight: 700; }
QScrollArea { border: none; background: transparent; }
QScrollBar:vertical { width: 9px; background: #111d26; margin: 0; }
QScrollBar:horizontal { height: 9px; background: #111d26; margin: 0; }
QScrollBar::handle { background: #385361; border-radius: 4px; min-height: 24px; min-width: 24px; }
QScrollBar::handle:hover { background: #527b85; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QSplitter::handle { background: #263a48; width: 4px; }
QSlider::groove:horizontal { height: 6px; background: #293d4d; border-radius: 3px; }
QSlider::sub-page:horizontal { background: #3ab89f; border-radius: 3px; }
QSlider::handle:horizontal { background: #72f3d4; width: 13px; margin: -4px 0; border-radius: 6px; }
QCheckBox { spacing: 7px; }
QProgressBar { background: #0c151e; border: 1px solid #344956; border-radius: 5px; text-align: center; }
QProgressBar::chunk { background: #3ab89f; border-radius: 4px; }
"""


def button(text, callback, name=None):
    control = QPushButton(text)
    if name:
        control.setObjectName(name)
    control.clicked.connect(callback)
    return control


def label(text, name="muted"):
    control = QLabel(text)
    control.setObjectName(name)
    return control


def spin(minimum, maximum, value, decimals=2, step=.1, suffix=""):
    control = QDoubleSpinBox()
    control.setRange(minimum, maximum)
    control.setDecimals(decimals)
    control.setSingleStep(step)
    control.setSuffix(suffix)
    control.setValue(value)
    return control


def time_text(seconds):
    milliseconds = round(max(0, seconds) * 1000)
    hours, remainder = divmod(milliseconds, 3600000)
    minutes, remainder = divmod(remainder, 60000)
    seconds, milliseconds = divmod(remainder, 1000)
    return f"{hours:02}:{minutes:02}:{seconds:02}.{milliseconds:03}"


class Preview(QWidget):
    selected = Signal(int)
    edited = Signal()
    remove = Signal()

    def __init__(self, studio):
        super().__init__()
        self.studio = studio
        self.image = QImage()
        self.drag = None
        self.alignment_guides = NO_GUIDES
        self.setMinimumSize(420, 270)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setMouseTracking(True)

    def canvas(self):
        w, h = self.studio.resolution()
        scale = min((self.width()-24)/w, (self.height()-24)/h)
        width, height = w*max(0, scale), h*max(0, scale)
        return QRectF((self.width()-width)/2, (self.height()-height)/2, width, height)

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        p.fillRect(self.rect(), QColor("#090f15"))
        canvas = self.canvas()
        if canvas.isEmpty():
            return
        p.fillRect(canvas, QColor("#172731"))
        if not self.image.isNull():
            size = self.image.size().scaled(canvas.size().toSize(), Qt.AspectRatioMode.KeepAspectRatio)
            target = QRectF(canvas.center().x()-size.width()/2, canvas.center().y()-size.height()/2,
                            size.width(), size.height())
            p.fillRect(canvas, QColor("#000000"))
            p.drawImage(target, self.image)
        else:
            p.setPen(QPen(QColor("#243743"), 1))
            for i in range(1, 8):
                x = canvas.x() + canvas.width()*i/8
                p.drawLine(QPointF(x, canvas.y()), QPointF(x, canvas.bottom()))
            for i in range(1, 5):
                y = canvas.y() + canvas.height()*i/5
                p.drawLine(QPointF(canvas.x(), y), QPointF(canvas.right(), y))
            p.setPen(QColor("#7194a6"))
            p.setFont(QFont("Bahnschrift", 15))
            p.drawText(canvas, Qt.AlignmentFlag.AlignCenter, "VIDEO PREVIEW\nOpen an onboard video or design on the transparent canvas")
        p.save()
        p.setClipRect(canvas)
        draw_layout(p, self.studio.widgets, self.studio.ride, self.studio.time + self.studio.offset.value(), canvas)
        if self.studio.guides.isChecked():
            p.setPen(QPen(QColor("#70a6b0"), 1, Qt.PenStyle.DashLine))
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.drawRect(canvas.adjusted(canvas.width()*.05, canvas.height()*.05, -canvas.width()*.05, -canvas.height()*.05))
        index = self.studio.selection
        if 0 <= index < len(self.studio.widgets):
            widget = self.studio.widgets[index]
            rect = widget_rect(widget, canvas)
            p.save()
            p.translate(rect.center())
            p.rotate(widget.rotation)
            p.translate(-rect.center())
            p.setPen(QPen(QColor("#55f1d0"), 1.5))
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.drawRect(rect)
            p.setBrush(QColor("#55f1d0"))
            p.drawRect(QRectF(rect.right()-5, rect.bottom()-5, 10, 10))
            p.restore()
        draw_guides(p, canvas, self.alignment_guides)
        p.restore()
        p.end()

    def mousePressEvent(self, event):
        if event.button() != Qt.MouseButton.LeftButton:
            return
        self.setFocus()
        self.alignment_guides = NO_GUIDES
        canvas = self.canvas()
        point = event.position()
        for index in reversed(range(len(self.studio.widgets))):
            widget = self.studio.widgets[index]
            rect = widget_rect(widget, canvas)
            local = rotation_point(point, rect.center(), -widget.rotation)
            resize = index == self.studio.selection and QRectF(rect.right()-9, rect.bottom()-9, 18, 18).contains(local)
            if resize or rect.contains(local):
                self.selected.emit(index)
                self.drag = (index, point, deepcopy(widget), resize)
                return
        self.selected.emit(-1)

    def mouseMoveEvent(self, event):
        if self.drag is None:
            return
        index, start, original, resize = self.drag
        if index >= len(self.studio.widgets):
            return
        canvas = self.canvas()
        if canvas.isEmpty():
            return
        delta = event.position()-start
        widget = self.studio.widgets[index]
        self.alignment_guides = NO_GUIDES
        snapping = self.studio.snapping.isChecked() and not event.modifiers() & Qt.KeyboardModifier.ControlModifier
        if resize:
            local = rotation_point(delta, QPointF(0, 0), -original.rotation)
            dw, dh = local.x()/canvas.width(), local.y()/canvas.height()
            if event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                dh = dw * original.h/original.w
            widget.w = clamp(original.w+dw, .025, 1-original.x)
            widget.h = clamp(original.h+dh, .025, 1-original.y)
            if snapping and original.rotation == 0 and not event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                self.alignment_guides = snap_resize(widget, self.studio.widgets, canvas, .025)
        else:
            widget.x = clamp(original.x+delta.x()/canvas.width(), 0, 1-widget.w)
            widget.y = clamp(original.y+delta.y()/canvas.height(), 0, 1-widget.h)
            if snapping:
                self.alignment_guides = snap_move(widget, self.studio.widgets, canvas)
        self.edited.emit()
        self.update()

    def mouseReleaseEvent(self, event):
        self.drag = None
        self.alignment_guides = NO_GUIDES
        self.update()

    def keyPressEvent(self, event):
        if event.key() == Qt.Key.Key_Delete:
            self.remove.emit()
            return
        moves = {Qt.Key.Key_Left: (-1, 0), Qt.Key.Key_Right: (1, 0),
                 Qt.Key.Key_Up: (0, -1), Qt.Key.Key_Down: (0, 1)}
        if event.key() in moves and 0 <= self.studio.selection < len(self.studio.widgets):
            x, y = moves[event.key()]
            widget = self.studio.widgets[self.studio.selection]
            step = .01 if event.modifiers() & Qt.KeyboardModifier.ShiftModifier else .002
            widget.x = clamp(widget.x+x*step, 0, 1-widget.w)
            widget.y = clamp(widget.y+y*step, 0, 1-widget.h)
            self.edited.emit()
            self.update()
            return
        super().keyPressEvent(event)


class LoadThread(QThread):
    loaded = Signal(object)
    failed = Signal(str)

    def __init__(self, path, cc=None):
        super().__init__()
        self.path, self.cc = path, cc

    def run(self):
        try:
            self.loaded.emit(Ride.open(self.path, self.cc) if self.path else Ride.sample())
        except Exception as error:
            self.failed.emit(str(error))


class EncoderProbeThread(QThread):
    detected = Signal(object)

    def __init__(self):
        super().__init__()
        self.cancel = threading.Event()

    def run(self):
        try:
            for codec in CODEC_LABELS:
                for backend in BACKENDS[:-1]:
                    result = probe_encoder(codec, backend, cancel=self.cancel)
                    if not self.cancel.is_set():
                        self.detected.emit(result)
        except InterruptedError:
            pass


class ExportThread(QThread):
    progress = Signal(int, int)
    failed = Signal(str)
    succeeded = Signal(str, str)
    encoding = Signal(str)

    def __init__(self, settings, widgets, ride):
        super().__init__()
        self.settings, self.widgets, self.ride = settings, deepcopy(widgets), ride
        self.cancel = threading.Event()

    def run(self):
        try:
            used = export_video(self.settings, self.widgets, self.ride, self.progress.emit,
                                self.cancel, self.encoding.emit)
            self.succeeded.emit(str(self.settings.destination), used)
        except InterruptedError:
            self.failed.emit("Export cancelled")
        except Exception as error:
            self.failed.emit(str(error))


class ExportDialog(QDialog):
    def __init__(self, studio):
        super().__init__(studio)
        self.studio = studio
        self.setWindowTitle("Export video")
        self.setMinimumWidth(420)
        layout = QFormLayout(self)
        self.format = QComboBox()
        self.format.addItem("Composited MP4 (H.264 + audio)", "h264")
        self.format.addItem("Composited MP4 (H.265 / HEVC + audio)", "hevc")
        self.format.addItem("Transparent MOV (QuickTime PNG)", "png")
        if studio.video is None:
            self.format.setCurrentIndex(2)
            self.format.model().item(0).setEnabled(False)
            self.format.model().item(1).setEnabled(False)
        self.encoder = QComboBox()
        self.encoder.setMinimumWidth(290)
        self.encoder_info = label("")
        self.encoder_info.setWordWrap(True)
        self.resolution = QComboBox()
        self.resolution.addItems([f"{key}  ·  {w} × {h}" for key, (w,h) in RESOLUTIONS.items()])
        self.resolution.setCurrentIndex(studio.output.currentIndex())
        self.resolution.setEnabled(False)
        self.fps = QComboBox()
        self.fps.addItems(["30", "60"])
        self.fps.setCurrentIndex(1)
        length = max(.001, studio.duration())
        self.start = spin(0, length, 0, 3, 1, " s")
        self.end = spin(0, length, length, 3, 1, " s")
        layout.addRow("Format", self.format)
        layout.addRow("Encoder", self.encoder)
        layout.addRow(self.encoder_info)
        layout.addRow("Canvas", self.resolution)
        layout.addRow("Frame rate", self.fps)
        layout.addRow("Start", self.start)
        layout.addRow("End", self.end)
        layout.addRow("Telemetry offset", label(f"{studio.offset.value():+.3f} s"))
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        layout.addRow(buttons)
        self.format.currentIndexChanged.connect(self.refresh_encoders)
        self.encoder.currentIndexChanged.connect(self.update_encoder_info)
        studio.encoder_detected.connect(self.refresh_encoders)
        self.refresh_encoders()

    def refresh_encoders(self, *_):
        codec = self.format.currentData()
        previous = self.encoder.currentData() if self.encoder.isEnabled() else "auto"
        previous = previous or "auto"
        with QSignalBlocker(self.encoder):
            self.encoder.clear()
            if codec == "png":
                self.encoder.addItem("CPU · QuickTime PNG", "cpu")
                self.encoder.setEnabled(False)
            else:
                self.encoder.setEnabled(True)
                self.encoder.addItem("Automatic (recommended)", "auto")
                for backend in BACKENDS:
                    name = BACKEND_LABELS[backend]
                    result = self.studio.encoder_results.get((codec, backend))
                    if backend == "cpu":
                        suffix, enabled, detail = "", True, "Software encode on the CPU"
                    elif result is None:
                        suffix, enabled, detail = " · testing…", False, "Hardware test is running"
                    else:
                        suffix = " · available" if result.available else " · unavailable"
                        enabled, detail = result.available, result.detail
                    self.encoder.addItem(name + suffix, backend)
                    item = self.encoder.model().item(self.encoder.count()-1)
                    item.setEnabled(enabled)
                    item.setToolTip(detail)
                index = self.encoder.findData(previous)
                if index < 0 or not self.encoder.model().item(index).isEnabled():
                    index = 0
                self.encoder.setCurrentIndex(index)
        self.update_encoder_info()

    def update_encoder_info(self, *_):
        codec = self.format.currentData()
        backend = self.encoder.currentData()
        if codec == "png":
            self.encoder_info.setText("Lossless PNG preserves the original 8-bit RGBA pixels and alpha channel.")
        elif backend == "auto":
            available = [BACKEND_LABELS[key] for key in BACKENDS[:-1]
                         if (result := self.studio.encoder_results.get((codec, key))) and result.available]
            pending = any((codec, key) not in self.studio.encoder_results for key in BACKENDS[:-1])
            if available:
                message = "Detected " + ", ".join(available) + "."
            elif pending:
                message = "Hardware detection is running."
            else:
                message = "No usable hardware encoder detected. CPU is available."
            self.encoder_info.setText(message + " Automatic rechecks the export size and frame rate, with CPU fallback.")
        elif backend == "cpu":
            self.encoder_info.setText("Software encoding using " + encoder_label(codec, backend) + ".")
        else:
            self.encoder_info.setText(encoder_label(codec, backend) + ". Rechecked at the requested output settings.")

    def done(self, result):
        self.studio.encoder_detected.disconnect(self.refresh_encoders)
        super().done(result)

    def accept(self):
        if self.end.value() <= self.start.value():
            QMessageBox.warning(self, "Export range", "End must be after start.")
            return
        super().accept()


class Studio(QMainWindow):
    encoder_detected = Signal(object)

    def __init__(self, cc="gcc"):
        super().__init__()
        self.cc = cc
        self.ride = Ride.sample()
        self.ride_path = None
        self.video = None
        self.widgets = preset("Track")
        self.selection = -1
        self.time = 0.0
        self.inspector_busy = False
        self.load_thread = None
        self.export_thread = None
        self.encoder_results = {}
        self.encoder_probe = EncoderProbeThread()
        self.encoder_probe.detected.connect(self.encoder_result)
        self.sample_playing = False
        self.sample_clock = QElapsedTimer()
        self.sample_start = 0.0
        self.setWindowTitle("MT-07 Overlay Studio")
        self.resize(1530, 930)
        self.setMinimumSize(1050, 700)
        central = QWidget()
        self.setCentralWidget(central)
        outer = QVBoxLayout(central)
        outer.setContentsMargins(14, 14, 14, 12)
        header = QFrame()
        header.setObjectName("header")
        head = QHBoxLayout(header)
        brand = label("MT-07  /  OVERLAY STUDIO", "brand")
        head.addWidget(brand)
        head.addStretch()
        head.addWidget(button("Open .mt07", self.open_ride))
        head.addWidget(button("Open video", self.open_video))
        head.addWidget(button("Sample ride", lambda: self.load_ride(None)))
        head.addWidget(button("Load layout", self.load_preset_file))
        head.addWidget(button("Save layout", self.save_preset_file))
        head.addWidget(button("Export video", self.export, "primary"))
        outer.addWidget(header)
        splitter = QSplitter()
        splitter.setChildrenCollapsible(False)
        self.tabs = QTabWidget()
        self.tabs.addTab(splitter, "Overlay Studio")
        outer.addWidget(self.tabs, 1)
        splitter.addWidget(self.build_library())
        splitter.addWidget(self.build_center())
        splitter.addWidget(self.build_inspector())
        splitter.setSizes([255, 970, 265])
        splitter.setStretchFactor(1, 1)
        self.gauge_builder = GaugeBuilder(self)
        self.tabs.addTab(self.gauge_builder, "Gauge Builder")
        self.tabs.currentChanged.connect(self.tab_changed)
        self.status = label(self.ride.details)
        self.status.setWordWrap(True)
        outer.addWidget(self.status)
        self.player = QMediaPlayer(self)
        self.audio = QAudioOutput(self)
        self.audio.setVolume(.45)
        self.player.setAudioOutput(self.audio)
        self.sink = QVideoSink(self)
        self.player.setVideoSink(self.sink)
        self.sink.videoFrameChanged.connect(self.video_frame)
        self.player.positionChanged.connect(lambda value: self.set_time(value/1000))
        self.player.durationChanged.connect(lambda _: self.update_duration())
        self.player.playbackStateChanged.connect(self.update_play_button)
        self.player.errorOccurred.connect(lambda _, message: self.status.setText("Video preview: "+message))
        self.timer = QTimer(self)
        self.timer.setInterval(16)
        self.timer.timeout.connect(self.tick)
        self.timer.start()
        self.update_duration()
        self.refresh_layers()
        self.select(0)
        self.encoder_probe.start()

    def tab_changed(self, index):
        if index == 1:
            self.gauge_builder.update_target_actions()
        else:
            self.gauge_builder.pause()

    def encoder_result(self, result):
        self.encoder_results[(result.codec, result.backend)] = result
        self.encoder_detected.emit(result)

    def build_library(self):
        panel = QFrame()
        panel.setObjectName("sidebar")
        panel.setMinimumWidth(208)
        panel.setMaximumWidth(330)
        layout = QVBoxLayout(panel)
        layout.addWidget(label("WIDGET LIBRARY", "section"))
        layout.addWidget(label("Click to place on the canvas"))
        grid = QGridLayout()
        for i, (kind, (name, _, _)) in enumerate(WIDGETS.items()):
            control = button(name, lambda checked=False, k=kind: self.add_widget(k), "widget")
            grid.addWidget(control, i, 0)
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        contents = QWidget()
        contents.setLayout(grid)
        scroll.setWidget(contents)
        layout.addWidget(scroll, 2)
        line = QHBoxLayout()
        line.addWidget(label("LAYOUT", "section"))
        self.presets = QComboBox()
        self.presets.addItems(["Track", "Minimal", "Street", "Race HUD", "Empty"])
        line.addWidget(self.presets, 1)
        layout.addLayout(line)
        layout.addWidget(button("Apply preset", self.apply_preset))
        layout.addWidget(label("LAYERS  ·  TOP FIRST", "section"))
        self.layers = QListWidget()
        self.layers.currentRowChanged.connect(lambda row: self.select(len(self.widgets)-1-row if row >= 0 else -1))
        layout.addWidget(self.layers, 1)
        tools = QGridLayout()
        tools.addWidget(button("Duplicate", self.duplicate), 0, 0)
        tools.addWidget(button("Delete", self.delete), 0, 1)
        tools.addWidget(button("Bring forward", lambda: self.reorder(1)), 1, 0)
        tools.addWidget(button("Send backward", lambda: self.reorder(-1)), 1, 1)
        layout.addLayout(tools)
        return panel

    def build_center(self):
        center = QWidget()
        layout = QVBoxLayout(center)
        layout.setContentsMargins(9, 0, 9, 0)
        top = QHBoxLayout()
        self.ride_label = label(self.ride.name, "section")
        top.addWidget(self.ride_label)
        top.addStretch()
        self.output = QComboBox()
        self.output.addItems(RESOLUTIONS.keys())
        self.output.setCurrentText("1080p")
        self.output.currentTextChanged.connect(lambda _: self.preview.update())
        top.addWidget(self.output)
        self.guides = QCheckBox("Safe guides")
        self.guides.setChecked(True)
        self.guides.toggled.connect(lambda _: self.preview.update())
        top.addWidget(self.guides)
        self.snapping = QCheckBox("Snap to alignment")
        self.snapping.setChecked(True)
        self.snapping.setToolTip("Align overlay edges and centers. Hold Ctrl while dragging to bypass.")
        top.addWidget(self.snapping)
        layout.addLayout(top)
        self.preview = Preview(self)
        self.preview.selected.connect(self.select)
        self.preview.edited.connect(self.refresh_inspector)
        self.preview.remove.connect(self.delete)
        layout.addWidget(self.preview, 1)
        self.video_label = label("No video selected · transparent composition")
        layout.addWidget(self.video_label)
        transport = QHBoxLayout()
        self.play_button = button("Play", self.toggle_play, "primary")
        transport.addWidget(self.play_button)
        transport.addWidget(button("−5 s", lambda: self.seek(self.time-5)))
        transport.addWidget(button("+5 s", lambda: self.seek(self.time+5)))
        self.rate = QComboBox()
        self.rate.addItems(["0.5×", "1×", "2×"])
        self.rate.setCurrentIndex(1)
        self.rate.currentIndexChanged.connect(self.rate_changed)
        transport.addWidget(self.rate)
        self.clock = label("00:00:00.000")
        transport.addWidget(self.clock)
        transport.addStretch()
        self.marker = QComboBox()
        self.marker.setMinimumWidth(180)
        self.marker.activated.connect(self.seek_marker)
        transport.addWidget(self.marker)
        layout.addLayout(transport)
        self.timeline = QSlider(Qt.Orientation.Horizontal)
        self.timeline.valueChanged.connect(lambda value: self.seek(value/1000))
        layout.addWidget(self.timeline)
        sync = QHBoxLayout()
        sync.addWidget(label("TELEMETRY OFFSET", "section"))
        self.offset = spin(-86400, 86400, 0, 3, .1, " s")
        self.offset.setMinimumWidth(135)
        self.offset.valueChanged.connect(lambda _: self.update_clock())
        sync.addWidget(self.offset)
        sync.addWidget(button("−100 ms", lambda: self.offset.setValue(self.offset.value()-.1)))
        sync.addWidget(button("+100 ms", lambda: self.offset.setValue(self.offset.value()+.1)))
        self.telemetry_clock = label("Telemetry 00:00:00.000")
        sync.addWidget(self.telemetry_clock)
        sync.addStretch()
        self.ekf_button = button("Recompute EKF", self.recompute)
        self.ekf_button.setEnabled(False)
        sync.addWidget(self.ekf_button)
        layout.addLayout(sync)
        return center

    def build_inspector(self):
        panel = QFrame()
        panel.setObjectName("inspector")
        panel.setMinimumWidth(235)
        panel.setMaximumWidth(320)
        layout = QVBoxLayout(panel)
        self.inspector_title = label("WIDGET PROPERTIES", "section")
        layout.addWidget(self.inspector_title)
        layout.addWidget(label("Drag to move · corner to resize\nShift + drag locks aspect ratio"))
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        self.inspector = QWidget()
        form = QFormLayout(self.inspector)
        self.geometry = {}
        for key, name, maximum, initial in (("x","X position",100,5), ("y","Y position",100,5),
                                            ("w","Width",100,20), ("h","Height",100,20),
                                            ("rotation","Rotation",180,0), ("opacity","Opacity",100,100),
                                            ("panel_opacity","Panel opacity",100,77), ("font_scale","Text scale",140,100)):
            minimum = -180 if key == "rotation" else 60 if key == "font_scale" else 2.5 if key in ("w","h") else 0
            control = spin(minimum, maximum, initial, 1, 1, "°" if key == "rotation" else "%")
            control.valueChanged.connect(lambda value, k=key: self.set_property(k, value if k == "rotation" else value/100))
            self.geometry[key] = control
            form.addRow(name, control)
        self.panel = QCheckBox("Show background panel")
        self.panel.toggled.connect(lambda value: self.set_property("panel", value))
        form.addRow(self.panel)
        self.colors = {}
        for key, name in (("color","Accent"), ("text_color","Text"), ("background","Panel color")):
            control = button("", lambda checked=False, k=key: self.choose_color(k))
            self.colors[key] = control
            form.addRow(name, control)
        self.font = QComboBox()
        self.font.addItems(["Bahnschrift", "Segoe UI", "Arial", "Consolas", "Tahoma"])
        self.font.currentTextChanged.connect(lambda value: self.set_property("font", value))
        form.addRow("Font", self.font)
        self.speed_source = QComboBox()
        self.speed_source.addItems(SPEED_SOURCES)
        self.speed_source.currentTextChanged.connect(lambda value: self.set_property("source", value))
        form.addRow("Speed source", self.speed_source)
        self.maximum = QSpinBox()
        self.maximum.setRange(1000, 20000)
        self.maximum.setSingleStep(500)
        self.maximum.valueChanged.connect(lambda value: self.set_property("maximum", value))
        form.addRow("RPM maximum", self.maximum)
        self.redline = QSpinBox()
        self.redline.setRange(1000, 20000)
        self.redline.setSingleStep(250)
        self.redline.valueChanged.connect(lambda value: self.set_property("redline", value))
        form.addRow("Redline", self.redline)
        self.race_sections = QWidget()
        sections = QGridLayout(self.race_sections)
        sections.setContentsMargins(0, 6, 0, 0)
        sections.addWidget(label("VISIBLE RACE SECTIONS", "section"), 0, 0, 1, 2)
        self.race_checks = {}
        for i, key in enumerate(("gear", "rpm_strip", "speed", "rpm_readout", "lean", "throttle", "decel")):
            title = {"rpm_strip": "Shift lights", "rpm_readout": "RPM"}.get(key, RACE_MODULES[key][0])
            checkbox = QCheckBox(title)
            checkbox.toggled.connect(lambda checked, k=key: self.set_race_visibility(k, checked))
            self.race_checks[key] = checkbox
            sections.addWidget(checkbox, 1+i//2, i%2)
        form.addRow(self.race_sections)
        self.custom_edit = button("Edit custom gauge", lambda: self.gauge_builder.edit_selected())
        form.addRow(self.custom_edit)
        scroll.setWidget(self.inspector)
        layout.addWidget(scroll, 1)
        return panel

    def resolution(self):
        return RESOLUTIONS[self.output.currentText()]

    def duration(self):
        return self.player.duration()/1000 if self.video and self.player.duration() > 0 else self.ride.duration

    def update_duration(self):
        self.timeline.setRange(0, min(2147483647, round(self.duration()*1000)))
        self.marker.clear()
        self.marker.addItem("Jump to ride event", None)
        for marker in self.ride.markers:
            self.marker.addItem(f"{time_text(marker['t'])[3:8]} · {marker['label']}", marker["t"])
        self.set_time(clamp(self.time, 0, self.duration()))

    def set_time(self, value):
        self.time = clamp(value, 0, self.duration())
        with QSignalBlocker(self.timeline):
            self.timeline.setValue(round(self.time*1000))
        self.update_clock()

    def update_clock(self):
        self.clock.setText(f"{time_text(self.time)} / {time_text(self.duration())}")
        aligned = self.time+self.offset.value()
        self.telemetry_clock.setText("Telemetry " + ("−" if aligned < 0 else "") + time_text(abs(aligned)))
        self.preview.update()

    def seek(self, time_s):
        time_s = clamp(time_s, 0, self.duration())
        if self.video:
            self.player.setPosition(round(time_s*1000))
        else:
            self.sample_start = time_s
            self.sample_clock.restart()
        self.set_time(time_s)

    def seek_marker(self, index):
        time_s = self.marker.itemData(index)
        if time_s is not None:
            self.seek(time_s-self.offset.value())
        self.marker.setCurrentIndex(0)

    def video_frame(self, frame):
        if frame.isValid():
            image = frame.toImage()
            if not image.isNull():
                self.preview.image = image
                # Sample the overlay at decoded frame time during playback.
                # Some containers have a nonzero timestamp origin, so use the
                # media clock whenever the frame timestamp disagrees with it.
                frame_time = frame.startTime()/1_000_000
                media_time = self.player.position()/1000
                if self.player.playbackState() == QMediaPlayer.PlaybackState.PlayingState:
                    self.set_time(frame_time if frame_time >= 0 and abs(frame_time-media_time) < .5 else media_time)
                else:
                    self.preview.update()

    def playback_rate(self):
        return (.5, 1, 2)[self.rate.currentIndex()]

    def rate_changed(self):
        self.sample_start = self.time
        self.sample_clock.restart()
        self.player.setPlaybackRate(self.playback_rate())

    def toggle_play(self):
        if self.video:
            if self.player.playbackState() == QMediaPlayer.PlaybackState.PlayingState:
                self.player.pause()
            else:
                if self.time >= self.duration():
                    self.seek(0)
                self.player.play()
        else:
            self.sample_playing = not self.sample_playing
            if self.sample_playing:
                if self.time >= self.duration():
                    self.seek(0)
                self.sample_start = self.time
                self.sample_clock.restart()
            self.update_play_button()

    def update_play_button(self, *_):
        playing = self.player.playbackState() == QMediaPlayer.PlaybackState.PlayingState if self.video else self.sample_playing
        self.play_button.setText("Pause" if playing else "Play")

    def tick(self):
        if not self.video and self.sample_playing:
            current = self.sample_start+self.sample_clock.elapsed()/1000*self.playback_rate()
            self.set_time(current)
            if current >= self.duration():
                self.sample_playing = False
                self.update_play_button()

    def open_video(self):
        path, _ = QFileDialog.getOpenFileName(self, "Open onboard video", "", "Video (*.mp4 *.mov *.mkv *.avi *.webm *.m4v);;All files (*)")
        if not path:
            return
        self.sample_playing = False
        self.player.stop()
        self.video = Path(path)
        self.preview.image = QImage()
        self.video_label.setText(self.video.name)
        self.player.setSource(QUrl.fromLocalFile(str(self.video)))
        self.seek(0)
        self.update_play_button()
        self.update_duration()

    def open_ride(self):
        path, _ = QFileDialog.getOpenFileName(self, "Open MT-07 recording", "", "MT-07 captures (*.mt07)")
        if path:
            self.load_ride(Path(path))

    def load_ride(self, path, cc=None):
        if self.load_thread and self.load_thread.isRunning():
            return
        self.player.pause()
        self.sample_playing = False
        self.update_play_button()
        self.status.setText("Reading capture and preparing telemetry…")
        worker = LoadThread(path, cc)
        self.load_thread = worker
        self.ekf_button.setEnabled(False)
        worker.loaded.connect(lambda ride: self.ride_loaded(ride, path))
        worker.failed.connect(lambda error: (self.status.setText(error), QMessageBox.warning(self, "Capture error", error)))
        worker.finished.connect(lambda: self.ekf_button.setEnabled(self.ride_path is not None))
        worker.start()

    def ride_loaded(self, ride, path):
        self.ride, self.ride_path = ride, path
        self.ride_label.setText(ride.name)
        self.status.setText(ride.details)
        self.gauge_builder.set_ride(ride, self.time+self.offset.value())
        self.update_duration()
        self.preview.update()

    def recompute(self):
        if self.ride_path:
            self.load_ride(self.ride_path, self.cc)

    def refresh_layers(self):
        with QSignalBlocker(self.layers):
            self.layers.clear()
            for w in reversed(self.widgets):
                self.layers.addItem(w.display_name())
            self.layers.setCurrentRow(len(self.widgets)-1-self.selection if self.selection >= 0 else -1)
        self.refresh_inspector()
        self.preview.update()

    def select(self, index):
        self.selection = index if 0 <= index < len(self.widgets) else -1
        with QSignalBlocker(self.layers):
            self.layers.setCurrentRow(len(self.widgets)-1-self.selection if self.selection >= 0 else -1)
        self.refresh_inspector()
        self.preview.update()

    def refresh_inspector(self):
        self.inspector_busy = True
        try:
            widget = self.widgets[self.selection] if 0 <= self.selection < len(self.widgets) else None
            self.inspector.setEnabled(widget is not None)
            self.race_sections.setVisible(widget is not None and widget.kind == "race_hud")
            if widget is None:
                self.custom_edit.setVisible(False)
            self.inspector_title.setText(widget.display_name().upper() if widget else "WIDGET PROPERTIES")
            if widget is None:
                return
            for key, control in self.geometry.items():
                value = getattr(widget, key)
                control.setValue(value if key == "rotation" else value*100)
            self.panel.setChecked(widget.panel)
            if widget.kind == "race_hud":
                for key, checkbox in self.race_checks.items():
                    checkbox.setChecked(key not in widget.hidden_race_modules)
            for key, control in self.colors.items():
                color = getattr(widget, key)
                control.setText(color.upper())
                control.setStyleSheet(f"background: {color}; color: {'#0b1720' if QColor(color).lightness() > 120 else '#f3fbff'}")
            self.font.setCurrentText(widget.font)
            self.speed_source.setCurrentText(widget.source)
            self.speed_source.setEnabled(widget.kind in ("speed", "street", "race_hud"))
            self.maximum.setValue(widget.maximum)
            self.redline.setMaximum(widget.maximum)
            self.redline.setValue(widget.redline)
            self.maximum.setEnabled(widget.kind in ("rpm", "rpm_bar", "street", "race_hud"))
            self.redline.setEnabled(self.maximum.isEnabled())
            custom = widget.kind == "custom"
            self.custom_edit.setVisible(custom or widget.kind == "race_hud")
            self.custom_edit.setText("Edit Race HUD modules" if widget.kind == "race_hud" else "Edit custom gauge")
            self.font.setEnabled(not custom)
            self.geometry["font_scale"].setEnabled(not custom)
            for key, control in self.colors.items():
                control.setEnabled(not custom or key == "background")
        finally:
            self.inspector_busy = False

    def set_race_visibility(self, key, checked):
        if self.inspector_busy or not 0 <= self.selection < len(self.widgets):
            return
        widget = self.widgets[self.selection]
        if widget.kind != "race_hud":
            return
        hidden = set(widget.hidden_race_modules)
        if checked:
            hidden.discard(key)
        else:
            hidden.add(key)
        widget.hidden_race_modules = sorted(hidden)
        self.preview.update()

    def set_property(self, key, value):
        if self.inspector_busy or not 0 <= self.selection < len(self.widgets):
            return
        widget = self.widgets[self.selection]
        setattr(widget, key, value)
        widget.x = clamp(widget.x, 0, 1-widget.w)
        widget.y = clamp(widget.y, 0, 1-widget.h)
        widget.redline = min(widget.redline, widget.maximum)
        # Refresh only coupled controls; changing the edited field's precision
        # on each keystroke would interrupt keyboard entry.
        if key in ("w", "h", "x", "y", "maximum"):
            self.refresh_inspector()
        self.preview.update()

    def choose_color(self, key):
        if not 0 <= self.selection < len(self.widgets):
            return
        widget = self.widgets[self.selection]
        color = QColorDialog.getColor(QColor(getattr(widget, key)), self, "Widget color")
        if color.isValid():
            setattr(widget, key, color.name())
            self.refresh_inspector()
            self.preview.update()

    def add_widget(self, kind):
        if kind == "custom":
            self.tabs.setCurrentWidget(self.gauge_builder)
            return
        w, h = self.resolution()
        widget = Widget.create(kind, w/h)
        widget.x = max(0, .5-widget.w/2)
        widget.y = max(0, .5-widget.h/2)
        self.widgets.append(widget)
        self.selection = len(self.widgets)-1
        self.refresh_layers()

    def insert_custom_gauge(self, definition):
        gauge = GaugeDefinition.from_dict(asdict(definition))
        w, h = self.resolution()
        widget = Widget.create("custom", w/h)
        widget.gauge = gauge
        widget.w = clamp(gauge.width/1600, .05, .75)
        widget.h = clamp(widget.w*(w/h)*gauge.height/gauge.width, .025, .82)
        widget.x, widget.y = .5-widget.w/2, .5-widget.h/2
        self.widgets.append(widget)
        self.selection = len(self.widgets)-1
        self.refresh_layers()
        self.tabs.setCurrentIndex(0)

    def replace_custom_gauge(self, target, definition):
        if target is None or target.kind not in ("custom", "race_hud") or not any(w is target for w in self.widgets):
            return False
        gauge = GaugeDefinition.from_dict(asdict(definition))
        if target.kind == "race_hud":
            # The editable template includes its own background layer.
            target.kind = "custom"
            target.panel = False
            target.hidden_race_modules = []
        target.gauge = gauge
        self.refresh_layers()
        return True

    def duplicate(self):
        if self.selection < 0:
            return
        widget = deepcopy(self.widgets[self.selection])
        widget.x = min(1-widget.w, widget.x+.025)
        widget.y = min(1-widget.h, widget.y+.025)
        self.widgets.append(widget)
        self.selection = len(self.widgets)-1
        self.refresh_layers()

    def delete(self):
        if self.selection >= 0:
            self.widgets.pop(self.selection)
            self.selection = min(self.selection, len(self.widgets)-1)
            self.refresh_layers()

    def reorder(self, direction):
        if self.selection < 0:
            return
        next_index = self.selection+direction
        if 0 <= next_index < len(self.widgets):
            self.widgets[self.selection], self.widgets[next_index] = self.widgets[next_index], self.widgets[self.selection]
            self.selection = next_index
            self.refresh_layers()

    def apply_preset(self):
        self.widgets = [] if self.presets.currentText() == "Empty" else preset(self.presets.currentText())
        self.selection = 0 if self.widgets else -1
        self.refresh_layers()

    def save_preset_file(self):
        path, _ = QFileDialog.getSaveFileName(self, "Save overlay layout", "mt07-layout.json", "Overlay layout (*.json)")
        if path:
            try:
                save_layout(path, self.widgets, self.offset.value(), self.output.currentText())
                self.status.setText("Saved "+Path(path).name)
            except OSError as error:
                QMessageBox.warning(self, "Layout error", str(error))

    def load_preset_file(self):
        path, _ = QFileDialog.getOpenFileName(self, "Load overlay layout", "", "Overlay layout (*.json)")
        if path:
            try:
                self.widgets, offset, resolution = load_layout(path)
                self.offset.setValue(offset)
                self.output.setCurrentText(resolution)
                self.selection = 0 if self.widgets else -1
                self.refresh_layers()
            except (OSError, ValueError, TypeError) as error:
                QMessageBox.warning(self, "Layout error", str(error))

    def export(self):
        if self.export_thread and self.export_thread.isRunning():
            return
        dialog = ExportDialog(self)
        if dialog.exec() != QDialog.DialogCode.Accepted:
            dialog.deleteLater()
            return
        codec = dialog.format.currentData()
        transparent = codec == "png"
        backend = dialog.encoder.currentData()
        fps, start, end = int(dialog.fps.currentText()), dialog.start.value(), dialog.end.value()
        dialog.deleteLater()
        suffix = ".mov" if transparent else ".mp4"
        path, _ = QFileDialog.getSaveFileName(self, "Export overlay", "mt07-overlay"+suffix,
                                             "QuickTime PNG (*.mov)" if transparent else "MP4 (*.mp4)")
        if not path:
            return
        destination = Path(path)
        if destination.suffix.lower() != suffix:
            destination = destination.with_suffix(suffix)
        if destination.exists() and str(destination) != path:
            if QMessageBox.question(self, "Replace output?", f"Replace {destination.name}?") != QMessageBox.StandardButton.Yes:
                return
        self.player.pause()
        self.sample_playing = False
        self.update_play_button()
        width, height = self.resolution()
        settings = ExportSettings(destination, self.video, transparent, width, height,
                                  fps, start, end, self.offset.value(), codec, backend)
        worker = ExportThread(settings, self.widgets, self.ride)
        self.export_thread = worker
        progress = QProgressDialog("Rendering overlay frames…", "Cancel", 0, 100, self)
        progress.setWindowTitle("Exporting video")
        progress.setWindowModality(Qt.WindowModality.WindowModal)
        progress.setAutoClose(False)
        progress.setAutoReset(False)
        progress.setMinimumDuration(0)
        progress.canceled.connect(worker.cancel.set)
        worker.progress.connect(lambda current, total: progress.setValue(round(100*current/total)))
        worker.encoding.connect(lambda message: (progress.setLabelText(message), self.status.setText(message)))
        worker.succeeded.connect(lambda result, encoder: (progress.close(), self.status.setText("Exported "+result+" · "+encoder),
                                                           QMessageBox.information(self, "Export complete", result+"\n"+encoder)))
        worker.failed.connect(lambda error: (progress.close(), self.status.setText(error),
                                                QMessageBox.warning(self, "Export", error)))
        worker.finished.connect(progress.deleteLater)
        worker.start()

    def closeEvent(self, event):
        if self.export_thread and self.export_thread.isRunning():
            self.export_thread.cancel.set()
            self.status.setText("Cancelling export… close again when it finishes.")
            event.ignore()
        elif self.load_thread and self.load_thread.isRunning():
            self.status.setText("Wait for the capture to finish loading.")
            event.ignore()
        else:
            self.gauge_builder.pause()
            self.encoder_probe.cancel.set()
            self.encoder_probe.wait()
            self.player.stop()
            event.accept()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, nargs="?")
    parser.add_argument("--cc", default="gcc", help="Native compiler for optional EKF replay from source")
    parser.add_argument("--self-test", type=Path, help="Render and export a short sample to this directory")
    args = parser.parse_args()
    app = QApplication(sys.argv[:1])
    # The Windows platform normally discovers system fonts. The offscreen
    # platform used by the renderer's smoke tests does not.
    if os.name == "nt":
        fonts = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"
        for family, filenames in {
            "Segoe UI": ("segoeui.ttf", "segoeuib.ttf"),
            "Bahnschrift": ("bahnschrift.ttf",),
            "Arial": ("arial.ttf", "arialbd.ttf"),
            "Consolas": ("consola.ttf", "consolab.ttf"),
            "Tahoma": ("tahoma.ttf", "tahomabd.ttf"),
        }.items():
            if family not in QFontDatabase.families():
                for filename in filenames:
                    if (fonts / filename).is_file():
                        QFontDatabase.addApplicationFont(str(fonts / filename))
    app.setStyle("Fusion")
    app.setStyleSheet(STYLE)
    if args.self_test:
        from self_test import run
        try:
            run(args.self_test, app)
        except Exception:
            import traceback
            args.self_test.mkdir(parents=True, exist_ok=True)
            (args.self_test / "error.txt").write_text(traceback.format_exc(), encoding="utf-8")
            sys.exit(1)
        return
    studio = Studio(args.cc)
    studio.show()
    if args.capture:
        studio.load_ride(args.capture)
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
