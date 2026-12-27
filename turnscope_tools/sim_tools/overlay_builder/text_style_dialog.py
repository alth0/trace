"""Per-input colors and conditional gradient settings for multi-signal text."""
from copy import deepcopy
from dataclasses import asdict

from PySide6.QtCore import QRectF, QSignalBlocker
from PySide6.QtGui import QColor, QPainter
from PySide6.QtWidgets import (
    QCheckBox, QColorDialog, QComboBox, QDialog, QDialogButtonBox, QFormLayout, QFrame,
    QHBoxLayout, QLabel, QListWidget, QPushButton, QVBoxLayout,
)

from gauge_model import (MAX_FORMAT_RULES, PAINT_MODES, PRIMARY_INPUT, SIGNALS, GaugeElement,
                         TextPaint, TextStyle, TextStyleRule, ValueRule, bound_value, rule_context, signal_value)
from gauge_render import draw_rich_text
from rule_logic_dialog import RuleLogicDialog
from value_format_dialog import caption, number_input, signal_selector


class StyledPreview(QLabel):
    """Use the production text renderer in the editor as well as export."""
    def __init__(self):
        super().__init__()
        self.runs = None
        self.setWordWrap(True)
        self.setMinimumHeight(44)
        self.element = GaugeElement("label", font_size=25, text_color="#f3fbff", align="Left")

    def setText(self, value):
        self.runs = None
        super().setText(value)
        self.update()

    def set_runs(self, runs):
        self.runs = runs
        value = "".join(run[0] for run in runs)
        super().setText(value or "(blank)")
        self.setMinimumHeight(min(118, max(44, 32*(value.count("\n")+1))))
        self.update()

    def paintEvent(self, event):
        if self.runs is None or not any(run[0] for run in self.runs):
            super().paintEvent(event)
            return
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setRenderHint(QPainter.RenderHint.TextAntialiasing)
        draw_rich_text(painter, self.element, self.runs, QRectF(self.rect()).adjusted(3,3,-3,-3))
        painter.end()


class TextStyleDialog(QDialog):
    def __init__(self, parent, binding, frame, inherited):
        super().__init__(parent)
        self.setWindowTitle(f"Text colors · {{{binding.alias}}}")
        self.resize(800, 640)
        self.binding, self.frame, self.inherited = binding, frame, inherited
        self.draft = deepcopy(binding.style) if binding.style else TextStyle()
        self.overrides = {}
        self.busy = False
        layout = QVBoxLayout(self)
        layout.addWidget(caption("Choose the default color or gradient for this input. The first matching color rule overrides it."))
        body = QHBoxLayout()
        left = QVBoxLayout()
        left.addWidget(caption("Color rules · highest priority first"))
        self.rules = QListWidget()
        self.rules.currentRowChanged.connect(self.select_rule)
        left.addWidget(self.rules, 1)
        buttons = QHBoxLayout()
        self.add = QPushButton("Add rule")
        self.remove = QPushButton("Remove")
        self.up, self.down = QPushButton("Earlier"), QPushButton("Later")
        for control, callback in ((self.add,self.add_rule),(self.remove,self.remove_rule),
                                  (self.up,lambda: self.move_rule(-1)),(self.down,lambda: self.move_rule(1))):
            control.clicked.connect(callback)
            buttons.addWidget(control)
        left.addLayout(buttons)
        body.addLayout(left, 1)
        panel = QFrame()
        panel.setObjectName("inspector")
        self.form = QFormLayout(panel)
        self.mode = QComboBox()
        self.mode.addItems(PAINT_MODES)
        self.first_color, self.last_color = QPushButton(), QPushButton()
        self.first_color.clicked.connect(lambda: self.pick_color("color"))
        self.last_color.clicked.connect(lambda: self.pick_color("end_color"))
        self.source = signal_selector(binding.signal)
        self.minimum, self.maximum = number_input(), number_input()
        self.logic = QPushButton("Edit logic && signals…")
        self.logic.clicked.connect(self.edit_logic)
        self.form.addRow("Color mode", self.mode)
        self.form.addRow("Color / start", self.first_color)
        self.form.addRow("End color", self.last_color)
        self.swatch = QFrame()
        self.swatch.setFixedHeight(14)
        self.form.addRow("Gradient", self.swatch)
        self.form.addRow("Gradient input", self.source)
        self.form.addRow("Start value", self.minimum)
        self.form.addRow("End value", self.maximum)
        self.form.addRow(self.logic)
        self.hint = caption("", True)
        self.form.addRow(self.hint)
        self.mode.currentTextChanged.connect(self.change_mode)
        self.source.currentIndexChanged.connect(self.change_source)
        self.minimum.valueChanged.connect(self.update_range)
        self.maximum.valueChanged.connect(self.update_range)
        body.addWidget(panel, 1)
        layout.addLayout(body, 1)
        preview_panel = QFrame()
        preview_panel.setObjectName("inspector")
        preview_layout = QVBoxLayout(preview_panel)
        row = QHBoxLayout()
        row.addWidget(caption("Test signal"))
        self.test_signal = signal_selector(binding.signal)
        row.addWidget(self.test_signal, 1)
        reset = QPushButton("Use current inputs")
        reset.clicked.connect(self.reset_test)
        row.addWidget(reset)
        preview_layout.addLayout(row)
        row = QHBoxLayout()
        row.addWidget(caption("Test value"))
        self.test_value = number_input()
        row.addWidget(self.test_value, 1)
        self.no_input = QCheckBox("No input")
        row.addWidget(self.no_input)
        preview_layout.addLayout(row)
        self.status = caption("", True)
        preview_layout.addWidget(self.status)
        self.preview = StyledPreview()
        preview_layout.addWidget(self.preview)
        layout.addWidget(preview_panel)
        self.test_signal.currentIndexChanged.connect(self.load_test)
        self.test_value.valueChanged.connect(self.change_test)
        self.no_input.toggled.connect(self.change_test)
        self.buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setText("Apply colors")
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        layout.addWidget(self.buttons)
        self.refresh_rules(0)
        self.load_test()

    def paint_style(self):
        row = self.rules.currentRow()
        return self.draft.rules[row-1].paint if row > 0 else self.draft.default

    def resolve(self):
        primary = self.overrides.get(PRIMARY_INPUT, bound_value(self.binding,self.frame))
        return rule_context(primary,self.frame,self.overrides)

    def refresh_rules(self, row):
        with QSignalBlocker(self.rules):
            self.rules.clear()
            self.rules.addItem("Default · "+self.draft.default.mode)
            for i, rule in enumerate(self.draft.rules):
                self.rules.addItem(f"{i+1}. {rule.condition.logic} · {len(rule.condition.predicates) or 1} condition(s) → {rule.paint.mode}")
            self.rules.setCurrentRow(min(row,len(self.draft.rules)))
        self.select_rule(self.rules.currentRow())
        self.refresh_preview()

    def select_rule(self, row):
        self.busy = True
        paint = self.paint_style()
        self.mode.setCurrentText(paint.mode)
        self.source.setCurrentIndex(self.source.findData(paint.source))
        self.minimum.setValue(paint.minimum)
        self.maximum.setValue(paint.maximum)
        self.busy = False
        self.add.setEnabled(len(self.draft.rules)<MAX_FORMAT_RULES)
        self.remove.setEnabled(row>0)
        self.up.setEnabled(row>1)
        self.down.setEnabled(0<row<len(self.draft.rules))
        self.form.setRowVisible(self.logic,row>0)
        self.update_controls()

    def update_controls(self):
        paint = self.paint_style()
        for button, color in ((self.first_color,paint.color),(self.last_color,paint.end_color)):
            button.setText(color.upper())
            rgb = QColor(color)
            brightness = .2126*rgb.red()+.7152*rgb.green()+.0722*rgb.blue()
            button.setStyleSheet(f"background: {color}; color: {'#0b1720' if brightness>140 else '#f3fbff'}")
        self.form.setRowVisible(self.first_color,paint.mode!="Inherit")
        gradient = paint.mode in ("Text gradient","Value gradient")
        self.form.setRowVisible(self.last_color,gradient)
        self.form.setRowVisible(self.swatch,gradient)
        self.swatch.setStyleSheet(f"border-radius: 4px; background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 {paint.color}, stop:1 {paint.end_color});")
        for control in (self.source,self.minimum,self.maximum):
            self.form.setRowVisible(control,paint.mode=="Value gradient")
        hints = {"Inherit":"Use the layer's text or warning color.", "Solid":"Apply one color to this input's text and unit.",
                 "Text gradient":"Blend horizontally across the input's visible text.",
                 "Value gradient":"Blend the two colors using the selected signal. Values outside the range clamp to the endpoints. Missing data uses the layer color."}
        self.hint.setText(hints[paint.mode])

    def changed(self):
        self.refresh_rules(self.rules.currentRow())

    def change_mode(self, mode):
        if not self.busy:
            paint = self.paint_style()
            was_gradient = paint.mode == "Value gradient"
            paint.mode = mode
            if mode == "Value gradient" and not was_gradient:
                self.set_default_range(paint)
            self.changed()

    def set_default_range(self, paint):
        spec = SIGNALS[self.binding.signal if paint.source==PRIMARY_INPUT else paint.source]
        a,b = spec.minimum,spec.maximum
        if paint.source == PRIMARY_INPUT:
            a,b = sorted((a*self.binding.value_scale+self.binding.value_offset,b*self.binding.value_scale+self.binding.value_offset))
        paint.minimum,paint.maximum = a,b if b>a else a+1

    def change_source(self, *_):
        key = self.source.currentData()
        if not self.busy and key is not None:
            paint = self.paint_style()
            paint.source = key
            self.set_default_range(paint)
            self.changed()

    def update_range(self, *_):
        if not self.busy:
            paint = self.paint_style()
            paint.minimum,paint.maximum = self.minimum.value(),self.maximum.value()
            self.refresh_preview()

    def pick_color(self,key):
        paint = self.paint_style()
        chosen = QColorDialog.getColor(QColor(getattr(paint,key)),self,"Text color")
        if chosen.isValid():
            setattr(paint,key,chosen.name())
            self.changed()

    def add_rule(self):
        if len(self.draft.rules)<MAX_FORMAT_RULES:
            value = self.resolve()(PRIMARY_INPUT)
            self.draft.rules.append(TextStyleRule(ValueRule(">=", value if value is not None else 0)))
            self.refresh_rules(len(self.draft.rules))

    def remove_rule(self):
        row = self.rules.currentRow()
        if row>0:
            del self.draft.rules[row-1]
            self.refresh_rules(row)

    def move_rule(self,step):
        row = self.rules.currentRow()-1
        target = row+step
        if 0<=row<len(self.draft.rules) and 0<=target<len(self.draft.rules):
            self.draft.rules[row],self.draft.rules[target] = self.draft.rules[target],self.draft.rules[row]
            self.refresh_rules(target+1)

    def edit_logic(self):
        row = self.rules.currentRow()-1
        if row>=0:
            dialog = RuleLogicDialog(self,self.draft.rules[row].condition,self.binding.signal,self.resolve())
            if dialog.exec() == QDialog.DialogCode.Accepted:
                self.draft.rules[row].condition = dialog.draft
                self.changed()

    def load_test(self,*_):
        key = self.test_signal.currentData()
        if key is not None:
            value = self.resolve()(key)
            with QSignalBlocker(self.test_value),QSignalBlocker(self.no_input):
                self.test_value.setValue(value if value is not None else 0)
                self.no_input.setChecked(value is None)
            self.refresh_preview()

    def change_test(self,*_):
        key = self.test_signal.currentData()
        if key is not None:
            self.overrides[key] = None if self.no_input.isChecked() else self.test_value.value()
            self.refresh_preview()

    def reset_test(self):
        self.overrides.clear()
        self.load_test()

    def refresh_preview(self):
        self.test_value.setEnabled(not self.no_input.isChecked())
        try:
            TextStyle.from_dict(asdict(self.draft))
        except ValueError as error:
            self.status.setText(str(error))
            self.preview.setText("Check your gradient range or rules")
            self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(False)
            return
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(True)
        context = self.resolve()
        paint,index = self.draft.select(context)
        self.status.setText(("Default color" if index is None else f"Color rule {index+1} matched")+" · "+paint.mode)
        color,end = paint.resolve(context,self.inherited)
        self.preview.set_runs([(self.binding.render(self.frame,self.overrides),color,end)])
