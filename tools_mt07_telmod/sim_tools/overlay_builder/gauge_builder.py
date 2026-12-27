"""Interactive custom gauge editor embedded in Overlay Studio."""
from copy import deepcopy
from pathlib import Path

from PySide6.QtCore import QElapsedTimer, QPointF, QRectF, QSignalBlocker, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QPainter, QPen
from PySide6.QtWidgets import (
    QCheckBox, QColorDialog, QComboBox, QDialog, QDoubleSpinBox, QFileDialog, QFormLayout,
    QFrame, QGridLayout, QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem, QMessageBox,
    QPushButton, QScrollArea, QSizePolicy, QSlider, QSpinBox, QVBoxLayout, QWidget,
)

from gauge_model import (
    ALIGNMENTS, CONDITIONS, ELEMENTS, ORIENTATIONS, SHAPES, SIGNALS, SIGNAL_FORMATS,
    CUSTOM_FORMAT, IMAGE_FITS, CustomValueFormat, GaugeDefinition, GaugeElement, MultiSignalText, TextBinding, RACE_MODULES,
    bound_value, create_race_module, event_visible,
    formatted_value, load_gauge, race_hud_definition, save_gauge, signal_format_guide, value_readout, value_text,
)
from gauge_render import draw_gauge, element_rect, text_alignment
from value_format_dialog import ValueFormatDialog
from multisignal_dialog import EventFilterDialog, MultiSignalDialog
from gauge_assets import import_image
from alignment import NO_GUIDES, draw_guides, snap_move, snap_resize
from render import clamp, rotation_point


def button(text, callback, primary=False):
    control = QPushButton(text)
    if primary:
        control.setObjectName("primary")
    control.clicked.connect(callback)
    return control


def label(text, section=False):
    control = QLabel(text)
    control.setObjectName("section" if section else "muted")
    return control


class GaugeCanvas(QWidget):
    selected = Signal(int)
    edited = Signal()
    remove = Signal()

    def __init__(self, editor):
        super().__init__()
        self.editor = editor
        self.drag = None
        self.alignment_guides = NO_GUIDES
        self.setMinimumSize(320, 260)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)

    def canvas(self):
        gauge = self.editor.gauge
        scale = max(0, min((self.width()-30)/gauge.width, (self.height()-30)/gauge.height))
        w, h = gauge.width*scale, gauge.height*scale
        return QRectF((self.width()-w)/2, (self.height()-h)/2, w, h)

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.fillRect(self.rect(), QColor("#090f15"))
        canvas = self.canvas()
        if canvas.isEmpty():
            return
        p.fillRect(canvas, QColor("#172731"))
        p.save()
        p.setClipRect(canvas)
        tile = 16
        for row in range(int(canvas.height()//tile)+1):
            for col in range(int(canvas.width()//tile)+1):
                if (row+col)%2:
                    p.fillRect(QRectF(canvas.x()+col*tile, canvas.y()+row*tile, tile, tile), QColor("#1c303c"))
        gauge = self.editor.gauge
        p.save()
        p.translate(canvas.topLeft())
        p.scale(canvas.width()/gauge.width, canvas.height()/gauge.height)
        draw_gauge(p, gauge, self.editor.frame(), self.editor.preview_inactive.isChecked())
        p.restore()
        if 0 <= self.editor.selection < len(gauge.elements):
            e = gauge.elements[self.editor.selection]
            rect = element_rect(e, canvas)
            p.save()
            p.translate(rect.center())
            p.rotate(e.rotation)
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
        elements = self.editor.gauge.elements
        selected = self.editor.selection
        if 0 <= selected < len(elements):
            element = elements[selected]
            rect = element_rect(element, canvas)
            local = rotation_point(point, rect.center(), -element.rotation)
            if QRectF(rect.right()-9, rect.bottom()-9, 18, 18).contains(local):
                self.drag = (selected, point, deepcopy(element), True)
                return
        for index in reversed(range(len(elements))):
            element = elements[index]
            if not element.visible:
                continue
            rect = element_rect(element, canvas)
            local = rotation_point(point, rect.center(), -element.rotation)
            if rect.contains(local):
                self.selected.emit(index)
                self.drag = (index, point, deepcopy(element), False)
                return
        self.selected.emit(-1)

    def mouseMoveEvent(self, event):
        if self.drag is None:
            return
        index, start, original, resize = self.drag
        if index >= len(self.editor.gauge.elements):
            return
        canvas = self.canvas()
        if canvas.isEmpty():
            return
        delta = event.position()-start
        e = self.editor.gauge.elements[index]
        self.alignment_guides = NO_GUIDES
        snapping = self.editor.snapping.isChecked() and not event.modifiers() & Qt.KeyboardModifier.ControlModifier
        if resize:
            local = rotation_point(delta, QPointF(0, 0), -original.rotation)
            dw, dh = local.x()/canvas.width(), local.y()/canvas.height()
            if event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                dh = dw*original.h/original.w
            e.w, e.h = clamp(original.w+dw, .01, 1-original.x), clamp(original.h+dh, .01, 1-original.y)
            if snapping and original.rotation == 0 and not event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                self.alignment_guides = snap_resize(e, self.editor.gauge.elements, canvas, .01)
        else:
            e.x = clamp(original.x+delta.x()/canvas.width(), 0, 1-e.w)
            e.y = clamp(original.y+delta.y()/canvas.height(), 0, 1-e.h)
            if snapping:
                gauge, frame = self.editor.gauge, self.editor.frame()
                self.alignment_guides = snap_move(e, gauge.elements, canvas,
                    lambda peer: text_alignment(peer, frame, gauge, canvas))
        self.edited.emit()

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
        if event.key() in moves and 0 <= self.editor.selection < len(self.editor.gauge.elements):
            e = self.editor.gauge.elements[self.editor.selection]
            x, y = moves[event.key()]
            step = .01 if event.modifiers() & Qt.KeyboardModifier.ShiftModifier else .002
            e.x, e.y = clamp(e.x+x*step, 0, 1-e.w), clamp(e.y+y*step, 0, 1-e.h)
            self.edited.emit()
            return
        super().keyPressEvent(event)


class GaugeBuilder(QWidget):
    def __init__(self, studio):
        super().__init__()
        self.studio = studio
        self.ride = studio.ride
        self.gauge = GaugeDefinition.example()
        self.selection = 0
        self.target = None
        self.busy = False
        self.time = 0.0
        self.preview_clock = QElapsedTimer()
        self.preview_start = 0.0
        self.controls = {}
        self.visible_for = {}
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 8, 0, 0)
        header = QHBoxLayout()
        header.addWidget(label("GAUGE NAME", True))
        self.name = QLineEdit(self.gauge.name)
        self.name.setMaxLength(80)
        self.name.editingFinished.connect(self.update_name)
        header.addWidget(self.name, 1)
        header.addWidget(label("Canvas"))
        self.width = QSpinBox()
        self.height = QSpinBox()
        for control, value in ((self.width, self.gauge.width), (self.height, self.gauge.height)):
            control.setRange(64, 2048)
            control.setSingleStep(16)
            control.setValue(value)
            control.valueChanged.connect(self.update_size)
            header.addWidget(control)
        header.addWidget(button("New blank", self.new))
        header.addWidget(button("Example", self.example))
        header.addWidget(button("Race HUD", self.race_template))
        header.addWidget(button("Open gauge", self.open))
        header.addWidget(button("Save gauge", self.save))
        layout.addLayout(header)
        action = QHBoxLayout()
        self.notice = label("Draw on the canvas or enter exact element properties.")
        self.notice.setWordWrap(True)
        action.addWidget(self.notice, 1)
        self.edit_button = button("Edit selected overlay", self.edit_selected)
        self.update_button = button("Update selected overlay", self.update_overlay)
        action.addWidget(self.edit_button)
        action.addWidget(self.update_button)
        action.addWidget(button("Add to overlay", self.add_overlay, True))
        layout.addLayout(action)
        body = QHBoxLayout()
        body.addWidget(self.build_library())
        center = QVBoxLayout()
        preview_header = QHBoxLayout()
        preview_header.addWidget(label("LIVE GAUGE PREVIEW", True))
        preview_header.addStretch()
        self.snapping = QCheckBox("Snap to alignment")
        self.snapping.setChecked(True)
        self.snapping.setToolTip("Align layer edges, centers and text. Hold Ctrl while dragging to bypass.")
        preview_header.addWidget(self.snapping)
        self.ride_label = label(self.ride.name)
        preview_header.addWidget(self.ride_label)
        center.addLayout(preview_header)
        self.canvas = GaugeCanvas(self)
        self.canvas.selected.connect(self.select)
        self.canvas.edited.connect(self.sync_geometry)
        self.canvas.remove.connect(self.remove)
        center.addWidget(self.canvas, 1)
        preview_controls = QHBoxLayout()
        self.play_button = button("Play preview", self.toggle_play)
        preview_controls.addWidget(self.play_button)
        preview_controls.addWidget(button("Use Studio cursor", self.use_studio_cursor))
        self.preview_inactive = QCheckBox("Preview inactive layers")
        self.preview_inactive.setToolTip("Show layers with unmet event conditions in this editor only")
        self.preview_inactive.toggled.connect(self.canvas.update)
        preview_controls.addWidget(self.preview_inactive)
        self.clock = label("")
        preview_controls.addWidget(self.clock)
        preview_controls.addStretch()
        center.addLayout(preview_controls)
        self.timeline = QSlider(Qt.Orientation.Horizontal)
        self.timeline.valueChanged.connect(lambda value: self.seek(value/1000))
        center.addWidget(self.timeline)
        body.addLayout(center, 1)
        body.addWidget(self.build_inspector())
        layout.addLayout(body, 1)
        self.timer = QTimer(self)
        self.timer.setInterval(33)
        self.timer.timeout.connect(self.tick)
        self.set_ride(self.ride, 0)
        self.refresh_layers()
        self.update_target_actions()

    def build_library(self):
        panel = QFrame()
        panel.setObjectName("sidebar")
        panel.setMinimumWidth(210)
        panel.setMaximumWidth(260)
        layout = QVBoxLayout(panel)
        layout.addWidget(label("ELEMENTS", True))
        grid = QGridLayout()
        for i, (kind, name) in enumerate(ELEMENTS.items()):
            control = button(name, lambda checked=False, k=kind: self.add_element(k))
            control.setObjectName("widget")
            grid.addWidget(control, i//2, i%2)
        layout.addLayout(grid)
        layout.addWidget(label("LAYERS · TOP FIRST", True))
        self.layers = QListWidget()
        self.layers.currentRowChanged.connect(lambda row: self.select(len(self.gauge.elements)-1-row if row >= 0 else -1))
        self.layers.itemChanged.connect(self.layer_visibility)
        layout.addWidget(self.layers, 1)
        grid = QGridLayout()
        grid.addWidget(button("Duplicate", self.duplicate), 0, 0)
        grid.addWidget(button("Delete", self.remove), 0, 1)
        grid.addWidget(button("Forward", lambda: self.reorder(1)), 1, 0)
        grid.addWidget(button("Backward", lambda: self.reorder(-1)), 1, 1)
        layout.addLayout(grid)
        help_text = label("Drag to move. Resize from the bottom-right corner. Shift preserves proportions. Hold Ctrl for free positioning.")
        help_text.setWordWrap(True)
        layout.addWidget(help_text)
        return panel

    def build_inspector(self):
        panel = QFrame()
        panel.setObjectName("inspector")
        panel.setMinimumWidth(355)
        panel.setMaximumWidth(420)
        layout = QVBoxLayout(panel)
        self.inspector_title = label("ELEMENT PROPERTIES", True)
        layout.addWidget(self.inspector_title)
        self.live_value = label("")
        self.live_value.setWordWrap(True)
        self.live_value.setTextFormat(Qt.TextFormat.PlainText)
        layout.addWidget(self.live_value)
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.inspector = QWidget()
        self.form = QFormLayout(self.inspector)
        self.form.setContentsMargins(6, 8, 6, 8)
        self.form.setRowWrapPolicy(QFormLayout.RowWrapPolicy.WrapLongRows)
        self.form.setFieldGrowthPolicy(QFormLayout.FieldGrowthPolicy.AllNonFixedFieldsGrow)

        every = tuple(ELEMENTS)
        dynamic = ("value", "bar", "arc", "dial", "indicator")
        meter = ("bar", "arc", "dial")
        textual = ("label", "value", "multi_text", "indicator", "arc", "dial")
        def add(key, title, control, kinds=every):
            self.controls[key] = control
            self.visible_for[key] = kinds
            self.form.addRow(title, control)
        def line(key, title, kinds=every):
            control = QLineEdit()
            control.setMaxLength(240)
            control.textEdited.connect(lambda value: self.set_property(key, value))
            add(key, title, control, kinds)
        def choice(key, title, options, kinds=every):
            control = QComboBox()
            for option in options:
                control.addItem(option, option)
            control.currentIndexChanged.connect(lambda _: self.set_property(key, control.currentData()))
            add(key, title, control, kinds)
        def numeric(key, title, lo, hi, decimals=1, kinds=every, suffix="", integer=False, factor=1):
            control = QSpinBox() if integer else QDoubleSpinBox()
            if not integer:
                control.setDecimals(decimals)
            control.setRange(lo, hi)
            control.setSingleStep(1 if integer or factor != 1 else .1 if decimals else 1)
            control.setSuffix(suffix)
            control.valueChanged.connect(lambda value: self.set_property(key, value/factor if factor != 1 else value))
            add(key, title, control, kinds)
        def toggle(key, title, kinds=every):
            control = QCheckBox()
            control.toggled.connect(lambda value: self.set_property(key, value))
            add(key, title, control, kinds)
        def color(key, title, kinds=every):
            control = button("", lambda checked=False: self.choose_color(key))
            add(key, title, control, kinds)

        line("name", "Layer name")
        module = QComboBox()
        for key, (title, _, _) in RACE_MODULES.items():
            module.addItem(title, key)
        module.currentIndexChanged.connect(lambda _: self.set_property("module", module.currentData()))
        add("module", "Race HUD section", module, ("race_module",))
        signal = QComboBox()
        for key, spec in SIGNALS.items():
            signal.addItem(spec.label, key)
        signal.setEditable(True)
        signal.setInsertPolicy(QComboBox.InsertPolicy.NoInsert)
        signal.completer().setFilterMode(Qt.MatchFlag.MatchContains)
        signal.completer().setCaseSensitivity(Qt.CaseSensitivity.CaseInsensitive)
        signal.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        signal.setMinimumContentsLength(12)
        signal.view().setMinimumWidth(320)
        signal.currentIndexChanged.connect(self.bind_signal)
        signal.lineEdit().editingFinished.connect(self.restore_signal_selection)
        add("signal", "Input signal", signal, dynamic)
        line("text", "Text / prefix / ON", ("label", "value", "indicator"))
        line("suffix", "Suffix / OFF", ("value", "indicator"))
        choice("value_format", "Value format", SIGNAL_FORMATS, ("value",))
        self.format_hint = label("")
        self.format_hint.setWordWrap(True)
        self.format_hint.setTextFormat(Qt.TextFormat.PlainText)
        self.form.addRow(self.format_hint)
        self.format_edit = button("Edit value rules…", self.edit_value_format)
        self.form.addRow(self.format_edit)
        self.multisignal_edit = button("Combine signals…", self.edit_multisignal)
        self.form.addRow(self.multisignal_edit)
        self.asset_edit = button("Choose image / SVG…", self.choose_image)
        self.form.addRow(self.asset_edit)
        self.asset_name = label("")
        self.asset_name.setWordWrap(True)
        self.asset_name.setTextFormat(Qt.TextFormat.PlainText)
        self.form.addRow(self.asset_name)
        choice("image_fit", "Image fit", IMAGE_FITS, ("image",))
        self.event_edit = button("Visibility conditions…", self.edit_event_filter)
        self.form.addRow(self.event_edit)
        self.event_status = label("")
        self.event_status.setWordWrap(True)
        self.form.addRow(self.event_status)
        numeric("decimals", "Decimal places", 0, 6, kinds=("value",), integer=True)
        numeric("value_scale", "Input multiplier", -1e6, 1e6, 6, dynamic)
        numeric("value_offset", "Input offset", -1e9, 1e9, 6, dynamic)
        numeric("minimum", "Minimum", -1e9, 1e9, 3, meter)
        numeric("maximum", "Maximum", -1e9, 1e9, 3, meter)
        toggle("warning", "Warning color", (*meter, "value", "multi_text"))
        numeric("threshold", "Threshold", -1e9, 1e9, 3, (*meter, "indicator", "value", "multi_text"))
        choice("condition", "Active when", CONDITIONS, ("indicator",))
        numeric("segments", "Segments", 1, 100, kinds=("bar",), integer=True)
        choice("orientation", "Orientation", ORIENTATIONS, ("bar", "line"))
        numeric("start_angle", "Start angle", -360, 360, 1, ("arc", "dial"), "°")
        numeric("sweep", "Sweep", -360, 360, 1, ("arc", "dial"), "°")
        numeric("ticks", "Ticks", 0, 20, kinds=("arc", "dial"), integer=True)
        numeric("tick_scale", "Tick multiplier", -1e6, 1e6, 6, ("race_module",))
        toggle("tick_labels", "Tick numbers", ("arc", "dial"))
        choice("shape", "Shape", SHAPES, ("indicator", "shape"))
        numeric("corner", "Corner radius", 0, 100, 1, ("bar", "indicator", "shape"), " px")
        numeric("stroke", "Stroke / arc width", 0, 100, 1, ("shape", "indicator", "line", "arc", "dial"), " px")
        color("color", "Fill / active", ("bar", "arc", "dial", "indicator", "shape", "line"))
        color("track_color", "Track / inactive", ("bar", "arc", "dial", "indicator"))
        color("warning_color", "Warning", (*meter, "value", "multi_text"))
        color("border_color", "Outline", ("shape", "indicator"))
        numeric("fill_opacity", "Fill opacity", 0, 100, 1, ("shape", "indicator"), "%", factor=100)
        color("text_color", "Text / tick color", textual)
        choice("font", "Font", ("Bahnschrift", "Segoe UI", "Arial", "Consolas", "Tahoma"), textual)
        numeric("font_size", "Text size", 6, 300, kinds=textual, integer=True, suffix=" px")
        toggle("bold", "Bold", textual)
        toggle("italic", "Italic", textual)
        choice("align", "Text alignment", ALIGNMENTS, ("label", "value", "multi_text", "indicator"))
        for key, title in (("x", "X"), ("y", "Y"), ("w", "Width"), ("h", "Height")):
            numeric(key, title, 1 if key in ("w", "h") else 0, 100, 1, suffix="%", factor=100)
        numeric("rotation", "Rotation", -180, 180, 1, suffix="°")
        numeric("opacity", "Element opacity", 0, 100, 1, suffix="%", factor=100)
        scroll.setWidget(self.inspector)
        layout.addWidget(scroll, 1)
        return panel

    def element(self):
        return self.gauge.elements[self.selection] if 0 <= self.selection < len(self.gauge.elements) else None

    def frame(self):
        return self.ride.frame(self.time)

    def set_ride(self, ride, current):
        self.ride = ride
        self.pause()
        self.ride_label.setText(ride.name)
        with QSignalBlocker(self.timeline):
            self.timeline.setRange(0, min(2147483647, round(ride.duration*1000)))
        self.seek(current)

    def seek(self, time_s):
        self.time = clamp(time_s, 0, self.ride.duration)
        self.preview_start = self.time
        self.preview_clock.restart()
        self.sync_time()

    def sync_time(self):
        with QSignalBlocker(self.timeline):
            self.timeline.setValue(round(self.time*1000))
        self.clock.setText(f"{self.time:.3f} / {self.ride.duration:.3f} s")
        self.update_live_value()
        self.canvas.update()

    def tick(self):
        self.time = min(self.ride.duration, self.preview_start+self.preview_clock.elapsed()/1000)
        self.sync_time()
        if self.time >= self.ride.duration:
            self.pause()

    def pause(self):
        self.timer.stop()
        self.play_button.setText("Play preview")

    def toggle_play(self):
        if self.timer.isActive():
            self.pause()
            return
        if self.time >= self.ride.duration:
            self.seek(0)
        self.preview_start = self.time
        self.preview_clock.restart()
        self.timer.start()
        self.play_button.setText("Pause preview")

    def use_studio_cursor(self):
        self.seek(self.studio.time+self.studio.offset.value())

    def update_live_value(self):
        e = self.element()
        frame = self.frame()
        if e and e.event_filter and e.event_filter.conditions:
            self.event_status.setText("Event conditions: " + ("visible" if event_visible(e, frame) else "hidden"))
        elif e:
            self.event_status.setText("Visibility: always")
        if e and e.kind == "multi_text":
            self.live_value.setText("LIVE  " + (e.multi_text.render(frame) or "(blank)"))
        elif e and e.kind == "image":
            self.live_value.setText(e.image_asset.name if e.image_asset else "Choose an image or SVG to display.")
        elif e and (e.kind in ("value", "bar", "arc", "dial", "indicator") or
                  (e.kind == "race_module" and e.module != "chassis")):
            spec = SIGNALS[e.signal]
            value = bound_value(e, self.frame())
            if e.kind == "value":
                reading = value_text(e, value, frame)
                self.live_value.setText(spec.label+"\nLIVE  "+(reading or "(blank)"))
            elif e.kind == "race_module" and self.race_property_visible(e.module, "value_format"):
                reading = value_readout(e, value, frame)
                self.live_value.setText(spec.label+"\nLIVE  "+(reading or "(blank)"))
            else:
                reading = formatted_value(value, e.signal, "Number", spec.decimals)
                self.live_value.setText(spec.label+"\nLIVE  "+reading)
        else:
            self.live_value.setText("Select an element to edit its properties.")

    def refresh_layers(self):
        with QSignalBlocker(self.layers):
            self.layers.clear()
            for e in reversed(self.gauge.elements):
                item = QListWidgetItem(e.name or ELEMENTS[e.kind])
                item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
                item.setCheckState(Qt.CheckState.Checked if e.visible else Qt.CheckState.Unchecked)
                self.layers.addItem(item)
            self.layers.setCurrentRow(len(self.gauge.elements)-1-self.selection if self.selection >= 0 else -1)
        self.refresh_inspector()
        self.canvas.update()

    def layer_visibility(self, item):
        index = len(self.gauge.elements)-1-self.layers.row(item)
        if 0 <= index < len(self.gauge.elements):
            self.gauge.elements[index].visible = item.checkState() == Qt.CheckState.Checked
            self.canvas.update()

    def select(self, index):
        self.selection = index if 0 <= index < len(self.gauge.elements) else -1
        with QSignalBlocker(self.layers):
            self.layers.setCurrentRow(len(self.gauge.elements)-1-self.selection if self.selection >= 0 else -1)
        self.refresh_inspector()
        self.canvas.update()

    def refresh_inspector(self):
        self.busy = True
        try:
            e = self.element()
            self.inspector.setEnabled(e is not None)
            self.inspector_title.setText(ELEMENTS[e.kind].upper() if e else "ELEMENT PROPERTIES")
            if not e:
                self.form.setRowVisible(self.format_hint, False)
                self.form.setRowVisible(self.format_edit, False)
                for control in (self.multisignal_edit, self.asset_edit, self.asset_name, self.event_edit, self.event_status):
                    self.form.setRowVisible(control, False)
                self.update_live_value()
                return
            self.form.labelForField(self.controls["text"]).setText(
                "Text" if e.kind == "label" else "Prefix" if e.kind == "value" else "Active text")
            self.form.labelForField(self.controls["suffix"]).setText(
                "Suffix / unit" if e.kind == "value" else "Inactive text")
            for key, control in self.controls.items():
                visible = self.race_property_visible(e.module, key) if e.kind == "race_module" else e.kind in self.visible_for[key]
                self.form.setRowVisible(control, visible)
                value = getattr(e, key)
                if isinstance(control, QComboBox):
                    control.setCurrentIndex(control.findData(value))
                    if control.isEditable():
                        control.lineEdit().setCursorPosition(0)
                elif isinstance(control, QLineEdit):
                    control.setText(value)
                elif isinstance(control, QCheckBox):
                    control.setChecked(value)
                elif isinstance(control, QPushButton):
                    control.setText(value.upper())
                    text_color = "#0b1720" if QColor(value).lightness() > 120 else "#f3fbff"
                    control.setStyleSheet(f"background: {value}; color: {text_color}")
                elif isinstance(control, (QDoubleSpinBox, QSpinBox)):
                    control.setValue(value*100 if key in ("x", "y", "w", "h", "opacity", "fill_opacity") else value)
            self.form.labelForField(self.controls["track_color"]).setText(
                "Chassis background" if e.kind == "race_module" and e.module == "chassis" else "Track / inactive")
            self.form.labelForField(self.controls["color"]).setText(
                "Accent / active" if e.kind == "race_module" else "Fill / active")
            if e.kind == "race_module":
                self.form.labelForField(self.controls["text"]).setText("Label / caption")
                self.form.labelForField(self.controls["suffix"]).setText("Unit")
            value_format_visible = e.kind == "value" or (e.kind == "race_module" and self.race_property_visible(e.module, "value_format"))
            self.form.setRowVisible(self.format_hint, value_format_visible)
            self.form.setRowVisible(self.format_edit, value_format_visible and e.value_format == CUSTOM_FORMAT)
            if value_format_visible:
                self.controls["value_format"].setItemText(0, f"Auto ({SIGNALS[e.signal].format})")
                self.format_hint.setText("Default: " + signal_format_guide(e.signal))
                custom = e.custom_format or CustomValueFormat.for_signal(e.signal)
                self.format_edit.setText(f"Edit value rules… ({len(custom.rules)})")
            self.form.setRowVisible(self.multisignal_edit, e.kind in ("value", "multi_text"))
            self.multisignal_edit.setText("Edit text inputs…" if e.kind == "multi_text" else "Combine signals…")
            self.form.setRowVisible(self.asset_edit, e.kind == "image")
            self.form.setRowVisible(self.asset_name, e.kind == "image")
            self.asset_name.setText(e.image_asset.name if e.image_asset else "No asset loaded")
            self.form.setRowVisible(self.event_edit, True)
            self.form.setRowVisible(self.event_status, True)
            count = len(e.event_filter.conditions) if e.event_filter else 0
            self.event_edit.setText(f"Visibility conditions… ({count})")
            self.controls["threshold"].setEnabled(e.kind == "indicator" or e.warning)
            self.form.labelForField(self.controls["threshold"]).setText("First input threshold" if e.kind == "multi_text" else "Threshold")
            self.controls["warning_color"].setEnabled(e.warning)
            self.update_live_value()
        finally:
            self.busy = False

    @staticmethod
    def race_property_visible(role, key):
        common = ("name", "module", "x", "y", "w", "h", "rotation", "opacity")
        if key in common:
            return True
        if role == "chassis":
            return key in ("color", "track_color", "border_color", "fill_opacity", "stroke")
        text = ("signal", "text", "suffix", "value_format", "decimals", "value_scale", "value_offset",
                "color", "text_color", "font", "font_size", "bold", "italic", "warning", "threshold", "warning_color")
        if role in ("gear", "speed", "rpm_readout"):
            return key in text
        meter = (*text, "minimum", "maximum", "track_color", "stroke")
        if role == "rpm_strip":
            return key in (*meter, "segments", "ticks", "tick_labels", "tick_scale") and key not in ("text", "suffix", "value_format", "decimals")
        if role == "lean":
            return key in (*meter, "ticks", "start_angle", "sweep")
        return key in (*meter, "segments", "border_color")

    def sync_geometry(self):
        e = self.element()
        if e:
            for key in ("x", "y", "w", "h"):
                with QSignalBlocker(self.controls[key]):
                    self.controls[key].setValue(getattr(e, key)*100)
        self.canvas.update()

    def restore_signal_selection(self):
        e = self.element()
        if e and not self.busy:
            control = self.controls["signal"]
            with QSignalBlocker(control):
                control.setCurrentIndex(control.findData(e.signal))

    def bind_signal(self, index):
        e = self.element()
        key = self.controls["signal"].itemData(index)
        if not self.busy and e and key in SIGNALS:
            e.bind(key)
            self.refresh_inspector()
            self.canvas.update()

    def set_property(self, key, value):
        e = self.element()
        if self.busy or not e or value is None:
            return
        if key == "module":
            if value != e.module:
                replacement = create_race_module(value)
                if e.name and e.name != RACE_MODULES[e.module][0]:
                    replacement.name = e.name
                for prop in ("x", "y", "w", "h", "rotation", "opacity", "visible"):
                    setattr(replacement, prop, getattr(e, prop))
                self.gauge.elements[self.selection] = replacement
                self.refresh_layers()
            return
        setattr(e, key, value)
        if key in ("x", "y", "w", "h"):
            e.x, e.y = clamp(e.x, 0, 1-e.w), clamp(e.y, 0, 1-e.h)
            self.sync_geometry()
        elif key in ("minimum", "maximum") and e.minimum >= e.maximum:
            if key == "minimum":
                e.minimum = max(-1e9, e.maximum-.001)
            else:
                e.maximum = min(1e9, e.minimum+.001)
            self.refresh_inspector()
        elif key == "sweep" and abs(value) < 1:
            e.sweep = 1 if value >= 0 else -1
            self.refresh_inspector()
        elif key == "value_format":
            if value == CUSTOM_FORMAT and e.custom_format is None:
                e.custom_format = CustomValueFormat.for_signal(e.signal)
            self.refresh_inspector()
        elif key == "warning":
            self.refresh_inspector()
        elif key == "name":
            item = self.layers.item(len(self.gauge.elements)-1-self.selection)
            if item:
                item.setText(value or ELEMENTS[e.kind])
        self.update_live_value()
        self.canvas.update()

    def edit_multisignal(self):
        e = self.element()
        if not e or e.kind not in ("value", "multi_text"):
            return
        definition = e.multi_text if e.kind == "multi_text" else MultiSignalText(
            e.text+"{"+e.signal+"}", [TextBinding.from_element(e, e.signal)])
        dialog = MultiSignalDialog(self, definition, self.frame(), e.text_color)
        if dialog.exec() == QDialog.DialogCode.Accepted:
            e.kind = "multi_text"
            e.multi_text = dialog.draft
            self.refresh_layers()

    def choose_image(self):
        e = self.element()
        if not e or e.kind != "image":
            return
        path, _ = QFileDialog.getOpenFileName(self, "Choose image or SVG", "", "Images (*.svg *.png *.jpg *.jpeg *.webp *.bmp *.gif)")
        if path:
            try:
                e.image_asset = import_image(path)
            except (OSError, ValueError) as error:
                QMessageBox.warning(self, "Image import", str(error))
                return
            self.refresh_inspector()
            self.canvas.update()

    def edit_event_filter(self):
        e = self.element()
        if not e:
            return
        dialog = EventFilterDialog(self, e.event_filter, self.frame())
        if dialog.exec() == QDialog.DialogCode.Accepted:
            e.event_filter = dialog.draft if dialog.draft.conditions else None
            self.refresh_inspector()
            self.canvas.update()

    def edit_value_format(self):
        e = self.element()
        if e is None or e.value_format != CUSTOM_FORMAT:
            return
        dialog = ValueFormatDialog(self, e, self.frame())
        if dialog.exec() == QDialog.DialogCode.Accepted:
            e.custom_format = dialog.custom
            e.decimals = dialog.draft.decimals
            self.refresh_inspector()
            self.canvas.update()

    def choose_color(self, key):
        e = self.element()
        if e:
            color = QColorDialog.getColor(QColor(getattr(e, key)), self, "Element color")
            if color.isValid():
                setattr(e, key, color.name())
                self.refresh_inspector()
                self.canvas.update()

    def add_element(self, kind):
        if len(self.gauge.elements) >= 100:
            self.notice.setText("A gauge supports up to 100 elements.")
            return
        e = GaugeElement.create(kind)
        e.x, e.y = (1-e.w)/2, (1-e.h)/2
        self.gauge.elements.append(e)
        self.selection = len(self.gauge.elements)-1
        self.refresh_layers()

    def duplicate(self):
        e = self.element()
        if e and len(self.gauge.elements) < 100:
            copy = deepcopy(e)
            copy.x, copy.y = min(1-copy.w, copy.x+.025), min(1-copy.h, copy.y+.025)
            self.gauge.elements.append(copy)
            self.selection = len(self.gauge.elements)-1
            self.refresh_layers()

    def remove(self):
        if self.element():
            self.gauge.elements.pop(self.selection)
            self.selection = min(self.selection, len(self.gauge.elements)-1)
            self.refresh_layers()

    def reorder(self, direction):
        index = self.selection+direction
        if self.element() and 0 <= index < len(self.gauge.elements):
            elements = self.gauge.elements
            elements[index], elements[self.selection] = elements[self.selection], elements[index]
            self.selection = index
            self.refresh_layers()

    def update_name(self):
        self.gauge.name = self.name.text().strip() or "Custom gauge"
        self.name.setText(self.gauge.name)

    def update_size(self):
        if self.busy:
            return
        self.gauge.width, self.gauge.height = self.width.value(), self.height.value()
        self.canvas.update()

    def set_definition(self, gauge, target=None):
        self.gauge, self.target = deepcopy(gauge), target
        self.selection = 0 if self.gauge.elements else -1
        self.busy = True
        self.name.setText(self.gauge.name)
        self.width.setValue(self.gauge.width)
        self.height.setValue(self.gauge.height)
        self.busy = False
        self.refresh_layers()
        self.update_target_actions()

    def new(self):
        self.set_definition(GaugeDefinition())
        self.notice.setText("Blank canvas. Add an element from the library.")

    def example(self):
        self.set_definition(GaugeDefinition.example())
        self.notice.setText("Example gauge loaded. Every element can be edited.")

    def race_template(self):
        self.set_definition(race_hud_definition())
        self.notice.setText("Race HUD loaded as individual editable modules. Check or uncheck layers to show or hide them.")

    def open(self):
        path, _ = QFileDialog.getOpenFileName(self, "Load custom gauge", "", "MT-07 gauge (*.json)")
        if path:
            try:
                self.set_definition(load_gauge(path))
                self.notice.setText("Opened " + Path(path).name)
            except (OSError, ValueError, TypeError) as error:
                QMessageBox.warning(self, "Gauge error", str(error))

    def save(self):
        self.update_name()
        path, _ = QFileDialog.getSaveFileName(self, "Save custom gauge", self.gauge.name + ".json", "MT-07 gauge (*.json)")
        if path:
            try:
                save_gauge(path, self.gauge)
                self.notice.setText("Saved " + Path(path).name)
            except (OSError, ValueError, TypeError) as error:
                QMessageBox.warning(self, "Gauge error", str(error))

    def selected_overlay(self):
        index = self.studio.selection
        if 0 <= index < len(self.studio.widgets):
            widget = self.studio.widgets[index]
            if widget.kind in ("custom", "race_hud"):
                return widget
        return None

    def update_target_actions(self):
        self.edit_button.setEnabled(self.selected_overlay() is not None)
        self.update_button.setEnabled(self.target is not None and any(w is self.target for w in self.studio.widgets))

    def edit_selected(self):
        widget = self.selected_overlay()
        if widget:
            gauge = widget.editable_gauge()
            self.set_definition(gauge, widget)
            self.notice.setText("Editing " + gauge.name + ". Use Update selected overlay to commit changes.")
            self.studio.tabs.setCurrentWidget(self)

    def add_overlay(self):
        self.update_name()
        try:
            self.studio.insert_custom_gauge(self.gauge)
        except (ValueError, TypeError) as error:
            QMessageBox.warning(self, "Gauge error", str(error))
            return
        self.notice.setText("Added " + self.gauge.name + " to the overlay.")

    def update_overlay(self):
        self.update_name()
        try:
            updated = self.studio.replace_custom_gauge(self.target, self.gauge)
        except (ValueError, TypeError) as error:
            QMessageBox.warning(self, "Gauge error", str(error))
            return
        if updated:
            self.notice.setText("Updated " + self.gauge.name + " in the overlay.")
        else:
            self.target = None
            self.notice.setText("The original overlay layer was removed. Use Add to overlay.")
        self.update_target_actions()
