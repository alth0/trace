"""Editors for multi-signal text and telemetry-driven layer visibility."""
from copy import deepcopy
from dataclasses import asdict
import re

from PySide6.QtCore import QSignalBlocker, Qt
from PySide6.QtWidgets import (
    QComboBox, QDialog, QDialogButtonBox, QFormLayout, QFrame, QHBoxLayout,
    QLineEdit, QListWidget, QPlainTextEdit, QPushButton, QSpinBox, QVBoxLayout,
)

from gauge_model import (
    CUSTOM_FORMAT, EVENT_CONDITIONS, MAX_TEXT_INPUTS, SIGNALS, SIGNAL_FORMATS,
    CustomValueFormat, EventCondition, EventFilter, GaugeElement, MultiSignalText, TextBinding,
    formatted_value, signal_format_guide, signal_value,
)
from value_format_dialog import ValueFormatDialog, caption, number_input, signal_selector
from text_style_dialog import StyledPreview, TextStyleDialog


def dialog_buttons(dialog):
    buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
    buttons.button(QDialogButtonBox.StandardButton.Ok).setText("Apply")
    buttons.accepted.connect(dialog.accept)
    buttons.rejected.connect(dialog.reject)
    return buttons


class MultiSignalDialog(QDialog):
    def __init__(self, parent, definition, frame, inherited="#f3fbff"):
        super().__init__(parent)
        self.setWindowTitle("Multi-signal live text")
        self.resize(820, 650)
        self.draft = deepcopy(definition)
        self.frame = frame
        self.inherited = inherited
        self.busy = False
        layout = QVBoxLayout(self)
        layout.addWidget(caption("Combine telemetry signals in a single text layer. Insert each input's named token into the template."))
        body = QHBoxLayout()
        left = QVBoxLayout()
        left.addWidget(caption("Inputs"))
        self.inputs = QListWidget()
        self.inputs.currentRowChanged.connect(self.select_input)
        left.addWidget(self.inputs, 1)
        actions = QHBoxLayout()
        self.add = QPushButton("Add input")
        self.add.clicked.connect(self.add_input)
        actions.addWidget(self.add)
        self.remove = QPushButton("Remove")
        self.remove.clicked.connect(self.remove_input)
        actions.addWidget(self.remove)
        left.addLayout(actions)
        self.insert = QPushButton("Insert selected token")
        self.insert.clicked.connect(self.insert_token)
        left.addWidget(self.insert)
        body.addLayout(left, 1)

        panel = QFrame()
        panel.setObjectName("inspector")
        form = QFormLayout(panel)
        self.alias = QLineEdit()
        self.alias.setMaxLength(32)
        self.alias.editingFinished.connect(self.rename_input)
        self.signal = signal_selector()
        self.signal.currentIndexChanged.connect(self.bind_signal)
        self.format = QComboBox()
        for fmt in SIGNAL_FORMATS:
            self.format.addItem(fmt, fmt)
        self.decimals = QSpinBox()
        self.decimals.setRange(0, 6)
        self.scale, self.offset = number_input(), number_input()
        self.scale.setRange(-1e6, 1e6)
        self.offset.setRange(-1e9, 1e9)
        self.suffix = QLineEdit()
        self.suffix.setMaxLength(80)
        form.addRow("Input name", self.alias)
        form.addRow("Input signal", self.signal)
        self.guide = caption("", True)
        form.addRow(self.guide)
        form.addRow("Value format", self.format)
        self.edit_rules = QPushButton("Edit value rules…")
        self.edit_rules.clicked.connect(self.edit_format)
        form.addRow(self.edit_rules)
        self.form = form
        form.addRow("Decimal places", self.decimals)
        form.addRow("Multiplier", self.scale)
        form.addRow("Offset", self.offset)
        form.addRow("Suffix / unit", self.suffix)
        self.style_edit = QPushButton("Text colors and conditions…")
        self.style_edit.clicked.connect(self.edit_style)
        form.addRow(self.style_edit)
        self.current = caption("", True)
        form.addRow(self.current)
        for control in (self.format, self.decimals, self.scale, self.offset, self.suffix):
            if isinstance(control, QComboBox):
                control.currentIndexChanged.connect(self.update_binding)
            elif isinstance(control, QLineEdit):
                control.textChanged.connect(self.update_binding)
            else:
                control.valueChanged.connect(self.update_binding)
        body.addWidget(panel, 1)
        layout.addLayout(body, 1)

        layout.addWidget(caption("Text template"))
        self.template = QPlainTextEdit(self.draft.template)
        self.template.setMaximumHeight(100)
        self.template.setPlaceholderText("Example: {speed}  |  GEAR {gear}  |  {rpm}")
        self.template.textChanged.connect(self.refresh_preview)
        layout.addWidget(self.template)
        self.status = caption("", True)
        layout.addWidget(self.status)
        layout.addWidget(caption("Preview at the current recording time"))
        self.preview = StyledPreview()
        layout.addWidget(self.preview)
        self.buttons = dialog_buttons(self)
        layout.addWidget(self.buttons)
        self.refresh_inputs(0)

    def binding(self):
        row = self.inputs.currentRow()
        return self.draft.inputs[row] if 0 <= row < len(self.draft.inputs) else None

    @staticmethod
    def describe(binding):
        return "{" + binding.alias + "}  ·  " + SIGNALS[binding.signal].label

    def refresh_inputs(self, row):
        with QSignalBlocker(self.inputs):
            self.inputs.clear()
            for binding in self.draft.inputs:
                self.inputs.addItem(self.describe(binding))
            self.inputs.setCurrentRow(min(row, len(self.draft.inputs)-1))
        self.select_input(self.inputs.currentRow())
        self.add.setEnabled(len(self.draft.inputs) < MAX_TEXT_INPUTS)
        self.remove.setEnabled(len(self.draft.inputs) > 1)
        self.refresh_preview()

    def select_input(self, _):
        binding = self.binding()
        if binding is None:
            return
        self.busy = True
        self.alias.setText(binding.alias)
        self.signal.setCurrentIndex(self.signal.findData(binding.signal))
        self.format.setItemText(0, f"Auto ({SIGNALS[binding.signal].format})")
        self.format.setCurrentIndex(self.format.findData(binding.value_format))
        self.decimals.setValue(binding.decimals)
        self.scale.setValue(binding.value_scale)
        self.offset.setValue(binding.value_offset)
        self.suffix.setText(binding.suffix)
        self.busy = False
        self.update_guide()

    def update_guide(self):
        binding = self.binding()
        if binding:
            self.guide.setText("Default: " + signal_format_guide(binding.signal))
            self.current.setText("Current reading: " + (binding.render(self.frame) or "(blank)"))
            self.form.setRowVisible(self.edit_rules, binding.value_format == CUSTOM_FORMAT)
            self.style_edit.setText(f"Text colors and conditions… ({len(binding.style.rules)})" if binding.style else "Text colors and conditions…")

    def bind_signal(self, index):
        binding = self.binding()
        key = self.signal.itemData(index)
        if not self.busy and binding and key in SIGNALS and key != binding.signal:
            row = self.inputs.currentRow()
            replacement = TextBinding.for_signal(key, binding.alias)
            replacement.style = binding.style
            if binding.value_format == CUSTOM_FORMAT:
                replacement.value_format, replacement.custom_format = binding.value_format, binding.custom_format
            self.draft.inputs[row] = replacement
            self.refresh_inputs(row)

    def rename_input(self):
        binding = self.binding()
        name = self.alias.text().strip()
        if self.busy or not binding or name == binding.alias:
            return
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,31}", name) or any(b.alias == name for b in self.draft.inputs):
            self.alias.setText(binding.alias)
            self.status.setText("Choose a unique name using letters, numbers and underscores.")
            return
        old = binding.alias
        binding.alias = name
        self.template.setPlainText(self.template.toPlainText().replace("{"+old+"}", "{"+name+"}"))
        self.inputs.currentItem().setText(self.describe(binding))
        self.refresh_preview()

    def update_binding(self, *_):
        binding = self.binding()
        if self.busy or binding is None:
            return
        binding.value_format = self.format.currentData()
        binding.decimals = self.decimals.value()
        binding.value_scale, binding.value_offset = self.scale.value(), self.offset.value()
        binding.suffix = self.suffix.text()
        if binding.value_format == CUSTOM_FORMAT and binding.custom_format is None:
            binding.custom_format = CustomValueFormat.for_signal(binding.signal)
        self.update_guide()
        self.refresh_preview()

    def edit_format(self):
        binding = self.binding()
        if binding:
            element = GaugeElement("value", signal=binding.signal, suffix=binding.suffix,
                                   value_format=binding.value_format, decimals=binding.decimals,
                                   value_scale=binding.value_scale, value_offset=binding.value_offset,
                                   custom_format=binding.custom_format)
            dialog = ValueFormatDialog(self, element, self.frame)
            if dialog.exec() == QDialog.DialogCode.Accepted:
                binding.custom_format = dialog.custom
                binding.decimals = dialog.draft.decimals
                self.select_input(self.inputs.currentRow())
                self.refresh_preview()

    def edit_style(self):
        binding = self.binding()
        if binding:
            dialog = TextStyleDialog(self, binding, self.frame, self.inherited)
            if dialog.exec() == QDialog.DialogCode.Accepted:
                binding.style = dialog.draft
                self.update_guide()
                self.refresh_preview()

    def add_input(self):
        if len(self.draft.inputs) >= MAX_TEXT_INPUTS:
            return
        used = {binding.alias for binding in self.draft.inputs}
        key = next((key for key in ("rpm", "speed", "gear", "roll", "pitch", "aps", "decel", "water") if key not in used), "rpm")
        alias = key
        suffix = 2
        while alias in used:
            alias = f"{key}_{suffix}"
            suffix += 1
        self.draft.inputs.append(TextBinding.for_signal(key, alias))
        self.refresh_inputs(len(self.draft.inputs)-1)
        template = self.template.toPlainText()
        self.template.setPlainText(template + ("  |  " if template else "") + "{"+alias+"}")

    def remove_input(self):
        row = self.inputs.currentRow()
        if row >= 0 and len(self.draft.inputs) > 1:
            removed = self.draft.inputs.pop(row)
            self.template.setPlainText(self.template.toPlainText().replace("{"+removed.alias+"}", ""))
            self.refresh_inputs(row)

    def insert_token(self):
        binding = self.binding()
        if binding:
            self.template.insertPlainText("{"+binding.alias+"}")
            self.template.setFocus()

    def refresh_preview(self):
        self.draft.template = self.template.toPlainText()
        try:
            MultiSignalText.from_dict(asdict(self.draft))
        except ValueError as error:
            self.status.setText(str(error))
            self.preview.setText("Check the template and inputs")
            self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(False)
            return
        self.status.setText("Each input uses its own format, conversion and unit. Unavailable inputs display their missing-data text.")
        self.preview.set_runs(self.draft.styled_runs(self.frame, self.inherited))
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(True)


class EventFilterDialog(QDialog):
    def __init__(self, parent, event_filter, frame):
        super().__init__(parent)
        self.setWindowTitle("Layer visibility conditions")
        self.resize(750, 440)
        self.draft = deepcopy(event_filter) if event_filter is not None else EventFilter()
        self.frame = frame
        self.busy = False
        layout = QVBoxLayout(self)
        layout.addWidget(caption("Show this layer while the selected telemetry conditions are satisfied. With no conditions, it is always visible."))
        row = QHBoxLayout()
        row.addWidget(caption("Match"))
        self.mode = QComboBox()
        self.mode.addItem("All conditions (AND)", "All")
        self.mode.addItem("Any condition (OR)", "Any")
        self.mode.setCurrentIndex(self.mode.findData(self.draft.mode))
        self.mode.currentIndexChanged.connect(self.update_mode)
        row.addWidget(self.mode)
        row.addStretch()
        layout.addLayout(row)
        body = QHBoxLayout()
        left = QVBoxLayout()
        self.conditions = QListWidget()
        self.conditions.currentRowChanged.connect(self.select_condition)
        left.addWidget(self.conditions, 1)
        actions = QHBoxLayout()
        self.add = QPushButton("Add condition")
        self.remove = QPushButton("Remove")
        self.add.clicked.connect(self.add_condition)
        self.remove.clicked.connect(self.remove_condition)
        actions.addWidget(self.add)
        actions.addWidget(self.remove)
        left.addLayout(actions)
        body.addLayout(left, 1)
        self.editor = QFrame()
        self.editor.setObjectName("inspector")
        self.form = QFormLayout(self.editor)
        self.signal = signal_selector()
        self.comparison = QComboBox()
        for key, title in EVENT_CONDITIONS.items():
            self.comparison.addItem(title, key)
        self.lower, self.upper = number_input(), number_input()
        self.form.addRow("Input signal", self.signal)
        self.guide = caption("", True)
        self.form.addRow(self.guide)
        self.form.addRow("Condition", self.comparison)
        self.form.addRow("Value / from", self.lower)
        self.form.addRow("Through", self.upper)
        self.current = caption("", True)
        self.form.addRow(self.current)
        self.signal.currentIndexChanged.connect(self.update_condition)
        self.comparison.currentIndexChanged.connect(self.update_condition)
        self.lower.valueChanged.connect(self.update_condition)
        self.upper.valueChanged.connect(self.update_condition)
        body.addWidget(self.editor, 1)
        layout.addLayout(body, 1)
        self.status = caption("")
        self.status.setStyleSheet("font-size: 18px; font-weight: 700; color: #58f0ca;")
        layout.addWidget(self.status)
        self.buttons = dialog_buttons(self)
        layout.addWidget(self.buttons)
        self.refresh_conditions(0)

    @staticmethod
    def describe(condition):
        name = SIGNALS[condition.signal].label
        comparison = EVENT_CONDITIONS[condition.condition]
        if condition.condition == "between":
            comparison += f" {condition.lower:g} and {condition.upper:g}"
        elif condition.condition not in ("available", "missing"):
            comparison += f" {condition.lower:g}"
        return name + " · " + comparison

    def selected(self):
        row = self.conditions.currentRow()
        return self.draft.conditions[row] if 0 <= row < len(self.draft.conditions) else None

    def refresh_conditions(self, row):
        with QSignalBlocker(self.conditions):
            self.conditions.clear()
            for condition in self.draft.conditions:
                self.conditions.addItem(self.describe(condition))
            self.conditions.setCurrentRow(min(row, len(self.draft.conditions)-1))
        self.select_condition(self.conditions.currentRow())
        self.add.setEnabled(len(self.draft.conditions) < 16)
        self.refresh_preview()

    def select_condition(self, _):
        condition = self.selected()
        self.editor.setEnabled(condition is not None)
        self.remove.setEnabled(condition is not None)
        if condition is None:
            return
        self.busy = True
        self.signal.setCurrentIndex(self.signal.findData(condition.signal))
        self.comparison.setCurrentIndex(self.comparison.findData(condition.condition))
        self.lower.setValue(condition.lower)
        self.upper.setValue(condition.upper)
        self.busy = False
        self.update_guide()

    def update_guide(self):
        condition = self.selected()
        if condition is not None:
            self.form.setRowVisible(self.lower, condition.condition not in ("available", "missing"))
            self.form.setRowVisible(self.upper, condition.condition == "between")
            self.guide.setText("Default: " + signal_format_guide(condition.signal))
            spec = SIGNALS[condition.signal]
            value = signal_value(self.frame, condition.signal)
            self.current.setText("Current input: " + formatted_value(value, condition.signal, "Number", spec.decimals))

    def update_condition(self, *_):
        condition = self.selected()
        if self.busy or condition is None or self.signal.currentData() not in SIGNALS:
            return
        condition.signal = self.signal.currentData()
        condition.condition = self.comparison.currentData()
        condition.lower, condition.upper = self.lower.value(), self.upper.value()
        self.conditions.currentItem().setText(self.describe(condition))
        self.update_guide()
        self.refresh_preview()

    def update_mode(self, *_):
        self.draft.mode = self.mode.currentData()
        self.refresh_preview()

    def add_condition(self):
        if len(self.draft.conditions) < 16:
            self.draft.conditions.append(EventCondition())
            self.refresh_conditions(len(self.draft.conditions)-1)

    def remove_condition(self):
        row = self.conditions.currentRow()
        if row >= 0:
            del self.draft.conditions[row]
            self.refresh_conditions(row)

    def refresh_preview(self):
        try:
            EventFilter.from_dict(asdict(self.draft))
        except ValueError as error:
            self.status.setText(str(error))
            self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(False)
            return
        self.status.setText("Visible at this time" if self.draft.matches(self.frame) else "Hidden at this time")
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(True)
