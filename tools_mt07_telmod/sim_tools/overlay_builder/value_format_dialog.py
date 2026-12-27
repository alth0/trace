"""Edit an ordered, signal-dependent live text format without writing code."""
from copy import deepcopy
from dataclasses import asdict

from PySide6.QtCore import QEvent, QSignalBlocker, Qt
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QDialog, QDialogButtonBox, QDoubleSpinBox, QFormLayout,
    QFrame, QHBoxLayout, QInputDialog, QLabel, QLineEdit, QListWidget, QPushButton, QSpinBox, QVBoxLayout,
)

from gauge_model import (
    CUSTOM_FORMAT, FORMAT_INPUT_LIMIT, MAX_FORMAT_RULES, RULE_CONDITIONS, SIGNALS,
    PRIMARY_INPUT, CustomValueFormat, ValueRule, bound_value, formatted_value, rule_context, signal_format_guide, signal_value,
    value_readout, value_text,
)


def caption(text, muted=False):
    control = QLabel(text)
    control.setTextFormat(Qt.TextFormat.PlainText)
    control.setWordWrap(True)
    if muted:
        control.setObjectName("muted")
    return control


def signal_selector(primary_signal=None):
    selector = QComboBox()
    if primary_signal is not None:
        selector.addItem("Primary · " + SIGNALS[primary_signal].label, PRIMARY_INPUT)
    for key, spec in SIGNALS.items():
        selector.addItem(spec.label, key)
    selector.setEditable(True)
    selector.setInsertPolicy(QComboBox.InsertPolicy.NoInsert)
    selector.completer().setFilterMode(Qt.MatchFlag.MatchContains)
    selector.completer().setCaseSensitivity(Qt.CaseSensitivity.CaseInsensitive)
    selector.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
    selector.setMinimumContentsLength(14)
    selector.view().setMinimumWidth(310)
    return selector


class ThresholdInput(QDoubleSpinBox):
    def textFromValue(self, value):
        text = super().textFromValue(value)
        separator = self.locale().decimalPoint()
        return text.rstrip("0").removesuffix(separator) if separator in text else text


def number_input():
    control = ThresholdInput()
    control.setRange(-FORMAT_INPUT_LIMIT, FORMAT_INPUT_LIMIT)
    control.setDecimals(6)
    control.setSingleStep(1)
    control.setKeyboardTracking(False)
    return control


def text_input():
    control = QLineEdit()
    control.setMaxLength(240)
    control.setPlaceholderText("Blank hides the reading")
    return control


class ValueFormatDialog(QDialog):
    def __init__(self, parent, element, frame):
        super().__init__(parent)
        self.setWindowTitle("Custom value format")
        self.resize(840, 710)
        self.draft = deepcopy(element)
        self.draft.value_format = CUSTOM_FORMAT
        self.draft.custom_format = self.draft.custom_format or CustomValueFormat.for_signal(element.signal)
        self.recorded_value = signal_value(frame, element.signal)
        self.current_input = bound_value(element, frame)
        self.frame = frame
        self.test_overrides = {}
        self.test_source = PRIMARY_INPUT
        self.template_fields = ()
        self.busy = False
        layout = QVBoxLayout(self)

        spec = SIGNALS[element.signal]
        layout.addWidget(caption(spec.label))
        raw = "Unavailable" if self.recorded_value is None else f"{self.recorded_value:g} {spec.unit}".strip()
        default = formatted_value(self.recorded_value, element.signal, "Auto", spec.decimals)
        self.guide = caption(f"Signal default: {signal_format_guide(element.signal)}\n"
                             f"Recorded input: {raw}   →   {default}", True)
        layout.addWidget(self.guide)
        layout.addWidget(caption("Rules can compare the primary input or other signals. The first matching rule wins."))

        content = QHBoxLayout()
        left = QVBoxLayout()
        left.addWidget(caption("Rules · highest priority first"))
        self.rules = QListWidget()
        self.rules.currentRowChanged.connect(self.select_rule)
        left.addWidget(self.rules, 1)
        actions = QHBoxLayout()
        self.add = QPushButton("Add rule")
        self.delete = QPushButton("Remove")
        self.up = QPushButton("↑")
        self.down = QPushButton("↓")
        self.up.setToolTip("Move earlier (higher priority)")
        self.down.setToolTip("Move later (lower priority)")
        for control, callback in ((self.add, self.add_rule), (self.delete, self.delete_rule),
                                  (self.up, lambda: self.move_rule(-1)), (self.down, lambda: self.move_rule(1))):
            control.clicked.connect(callback)
            actions.addWidget(control)
        left.addLayout(actions)
        reset = QPushButton("Use signal defaults")
        reset.setToolTip("Replace the draft rules with the selected signal's original format")
        reset.clicked.connect(self.reset_rules)
        left.addWidget(reset)
        content.addLayout(left, 1)

        right = QVBoxLayout()
        self.rule_editor = QFrame()
        self.rule_editor.setObjectName("inspector")
        editor = QFormLayout(self.rule_editor)
        self.rule_form = editor
        editor.addRow(caption("Selected rule"))
        self.condition = QComboBox()
        for key, title in RULE_CONDITIONS.items():
            self.condition.addItem(title, key)
        self.lower, self.upper = number_input(), number_input()
        self.output = text_input()
        editor.addRow("If input is", self.condition)
        editor.addRow("Value / from", self.lower)
        editor.addRow("Through", self.upper)
        self.logic_summary = caption("", True)
        editor.addRow(self.logic_summary)
        self.logic_edit = QPushButton("Edit logic && signals…")
        self.logic_edit.clicked.connect(self.edit_conditions)
        editor.addRow(self.logic_edit)
        editor.addRow("Show text", self.output)
        self.condition.currentIndexChanged.connect(self.update_rule)
        self.lower.valueChanged.connect(self.update_rule)
        self.upper.valueChanged.connect(self.update_rule)
        self.output.textChanged.connect(self.update_rule)
        right.addWidget(self.rule_editor)
        fallback_form = QFormLayout()
        self.fallback = text_input()
        self.missing = text_input()
        self.decimals = QSpinBox()
        self.decimals.setRange(0, 6)
        self.decimals.setValue(self.draft.decimals)
        fallback_form.addRow("Otherwise", self.fallback)
        fallback_form.addRow("No input", self.missing)
        fallback_form.addRow("Decimal places", self.decimals)
        self.fallback.textChanged.connect(self.update_options)
        self.missing.textChanged.connect(self.update_options)
        self.decimals.valueChanged.connect(self.update_options)
        right.addLayout(fallback_form)
        self.template_target = self.output
        self.template_fields = (self.output, self.fallback, self.missing)
        for field in self.template_fields:
            field.installEventFilter(self)
        insert = QPushButton("Insert signal token…")
        insert.setToolTip("Insert the selected signal's default reading into the last edited output field")
        insert.clicked.connect(self.insert_signal)
        right.addWidget(insert)
        right.addWidget(caption("Type any text. Use {value}, {abs} or {default} for the primary input. "
                                "Use a named token such as {rpm} or {gear} to display another signal with its default format. "
                                "Signals used only in conditions remain hidden.", True))
        right.addStretch()
        content.addLayout(right, 1)
        layout.addLayout(content, 1)

        preview = QFrame()
        preview.setObjectName("inspector")
        preview_layout = QVBoxLayout(preview)
        select_row = QHBoxLayout()
        select_row.addWidget(caption("Test signal"))
        self.test_signal = signal_selector(element.signal)
        select_row.addWidget(self.test_signal, 1)
        use_current = QPushButton("Use current inputs")
        use_current.clicked.connect(self.use_current)
        select_row.addWidget(use_current)
        preview_layout.addLayout(select_row)
        row = QHBoxLayout()
        row.addWidget(caption("Test value"))
        self.test_input = number_input()
        row.addWidget(self.test_input, 1)
        self.no_input = QCheckBox("No input")
        row.addWidget(self.no_input)
        preview_layout.addLayout(row)
        preview_layout.addWidget(caption("Override any signal to test your logic. Other inputs use the recording.", True))
        self.match = caption("", True)
        self.preview_text = caption("")
        self.preview_text.setStyleSheet("font-size: 24px; font-weight: 700; color: #58f0ca;")
        preview_layout.addWidget(self.match)
        preview_layout.addWidget(self.preview_text)
        self.preview_note = caption("Prefix and suffix are applied from the gauge properties. A blank reading hides the text."
                                    if element.kind == "value" else
                                    "The Race HUD module's label and units are controlled in its own properties.", True)
        preview_layout.addWidget(self.preview_note)
        layout.addWidget(preview)
        self.test_signal.currentIndexChanged.connect(self.load_test_input)
        self.test_signal.lineEdit().editingFinished.connect(self.restore_test_signal)
        self.test_input.valueChanged.connect(self.test_input_changed)
        self.no_input.toggled.connect(self.test_input_changed)
        self.buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setText("Apply format")
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        layout.addWidget(self.buttons)
        self.load_options()
        self.refresh_rules(0)
        self.use_current()

    @property
    def custom(self):
        return self.draft.custom_format

    def load_options(self):
        with QSignalBlocker(self.fallback), QSignalBlocker(self.missing):
            self.fallback.setText(self.custom.fallback)
            self.missing.setText(self.custom.missing)

    def refresh_rules(self, row):
        with QSignalBlocker(self.rules):
            self.rules.clear()
            for i, rule in enumerate(self.custom.rules):
                self.rules.addItem(self.rule_description(i, rule))
            self.rules.setCurrentRow(min(row, len(self.custom.rules)-1))
        self.select_rule(self.rules.currentRow())
        self.refresh_preview()

    @staticmethod
    def rule_description(index, rule):
        if rule.predicates:
            operator = "AND" if rule.logic == "All" else "OR"
            condition = f"{len(rule.predicates)} condition{'s' if len(rule.predicates) != 1 else ''} ({operator})"
        else:
            condition = (f"Between {rule.lower:g} and {rule.upper:g}" if rule.condition == "between"
                         else f"{RULE_CONDITIONS[rule.condition]} {rule.lower:g}")
        return f"{index+1}.  {condition}  →  {rule.output or '(blank)'}"

    def select_rule(self, row):
        self.busy = True
        valid = 0 <= row < len(self.custom.rules)
        self.rule_editor.setEnabled(valid)
        self.delete.setEnabled(valid)
        self.up.setEnabled(valid and row > 0)
        self.down.setEnabled(valid and row < len(self.custom.rules)-1)
        self.add.setEnabled(len(self.custom.rules) < MAX_FORMAT_RULES)
        if valid:
            rule = self.custom.rules[row]
            self.condition.setCurrentIndex(self.condition.findData(rule.condition))
            self.lower.setValue(rule.lower)
            self.upper.setValue(rule.upper)
            simple = not rule.predicates
            self.rule_form.setRowVisible(self.condition, simple)
            self.rule_form.setRowVisible(self.lower, simple)
            self.rule_form.setRowVisible(self.upper, simple and rule.condition == "between")
            self.rule_form.setRowVisible(self.logic_summary, not simple)
            if not simple:
                operator = "AND" if rule.logic == "All" else "OR"
                descriptions = [predicate.describe(self.draft.signal) for predicate in rule.predicates]
                self.logic_summary.setText(f"{operator} · {len(descriptions)} condition{'s' if len(descriptions) != 1 else ''}")
                self.logic_summary.setToolTip("\n".join(descriptions))
            self.output.setText(rule.output)
        self.busy = False

    def update_rule(self, *_):
        row = self.rules.currentRow()
        if self.busy or row < 0:
            return
        rule = self.custom.rules[row]
        if not rule.predicates:
            rule.condition = self.condition.currentData()
            rule.lower, rule.upper = self.lower.value(), self.upper.value()
            self.rule_form.setRowVisible(self.upper, rule.condition == "between")
        rule.output = self.output.text()
        self.rules.item(row).setText(self.rule_description(row, rule))
        self.refresh_preview()

    def add_rule(self):
        if len(self.custom.rules) < MAX_FORMAT_RULES:
            current = self.test_value(PRIMARY_INPUT)
            current = current if current is not None else 0
            self.custom.rules.append(ValueRule(lower=current, upper=current))
            self.refresh_rules(len(self.custom.rules)-1)

    def delete_rule(self):
        row = self.rules.currentRow()
        if row >= 0:
            del self.custom.rules[row]
            self.refresh_rules(row)

    def move_rule(self, step):
        row = self.rules.currentRow()
        target = row+step
        if 0 <= row < len(self.custom.rules) and 0 <= target < len(self.custom.rules):
            self.custom.rules[row], self.custom.rules[target] = self.custom.rules[target], self.custom.rules[row]
            self.refresh_rules(target)

    def edit_conditions(self):
        from rule_logic_dialog import RuleLogicDialog
        row = self.rules.currentRow()
        if row < 0:
            return
        rule = self.custom.rules[row]
        resolve = rule_context(self.test_value(PRIMARY_INPUT), self.frame, self.test_overrides)
        dialog = RuleLogicDialog(self, rule, self.draft.signal, resolve)
        if dialog.exec() == QDialog.DialogCode.Accepted:
            updated = dialog.draft
            # Keep the quick editor for a single ordinary primary comparison.
            predicate = updated.predicates[0]
            if (len(updated.predicates) == 1 and predicate.source == PRIMARY_INPUT and
                    predicate.condition in RULE_CONDITIONS and predicate.reference is None and not predicate.negate):
                updated.condition, updated.lower, updated.upper = predicate.condition, predicate.lower, predicate.upper
                updated.predicates = []
            self.custom.rules[row] = updated
            self.refresh_rules(row)

    def eventFilter(self, watched, event):
        if event.type() == QEvent.Type.FocusIn and watched in self.template_fields:
            self.template_target = watched
        return super().eventFilter(watched, event)

    def insert_signal(self):
        choices = {f"{{{key}}} · {spec.label}": key for key, spec in SIGNALS.items()}
        choice, accepted = QInputDialog.getItem(self, "Insert signal token", "Signal (default format, without unit)", list(choices), 0, False)
        if accepted:
            target = self.template_target if self.template_target.isEnabled() else self.fallback
            target.insert("{"+choices[choice]+"}")
            target.setFocus()

    def reset_rules(self):
        self.draft.custom_format = CustomValueFormat.for_signal(self.draft.signal)
        self.load_options()
        self.decimals.setValue(SIGNALS[self.draft.signal].decimals)
        self.refresh_rules(0)

    def update_options(self, *_):
        self.custom.fallback, self.custom.missing = self.fallback.text(), self.missing.text()
        self.draft.decimals = self.decimals.value()
        self.refresh_preview()

    def test_value(self, source):
        if source in self.test_overrides:
            return self.test_overrides[source]
        return self.current_input if source == PRIMARY_INPUT else signal_value(self.frame, source)

    def use_current(self):
        self.test_overrides.clear()
        self.load_test_input()

    def restore_test_signal(self):
        with QSignalBlocker(self.test_signal):
            index = self.test_signal.findData(self.test_source)
            self.test_signal.setCurrentIndex(index)
            self.test_signal.setEditText(self.test_signal.itemText(index))

    def load_test_input(self, *_):
        source = self.test_signal.currentData()
        if source is None:
            return
        self.test_source = source
        value = self.test_value(source)
        with QSignalBlocker(self.test_input), QSignalBlocker(self.no_input):
            self.test_input.setValue(value if value is not None else 0)
            self.no_input.setChecked(value is None)
        self.refresh_preview()

    def test_input_changed(self, *_):
        source = self.test_signal.currentData()
        if source is not None:
            self.test_overrides[source] = None if self.no_input.isChecked() else self.test_input.value()
        self.refresh_preview()

    def refresh_preview(self, *_):
        self.test_input.setEnabled(not self.no_input.isChecked())
        value = self.test_value(PRIMARY_INPUT)
        try:
            CustomValueFormat.from_dict(asdict(self.custom))
        except ValueError as error:
            self.match.setText(str(error))
            self.preview_text.setText("Check your rules")
            self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(False)
            return
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(True)
        _, index = self.custom.select(value, self.frame, self.test_overrides)
        reason = f"Rule {index+1} matched" if index is not None else "No primary input" if value is None else "Otherwise"
        default = formatted_value(value, self.draft.signal, "Auto", SIGNALS[self.draft.signal].decimals)
        self.match.setText(f"{reason}  ·  Primary default would display {default}")
        result = (value_text(self.draft, value, self.frame, self.test_overrides) if self.draft.kind == "value" else
                  value_readout(self.draft, value, self.frame, self.test_overrides))
        self.preview_text.setText(result or "(blank)")
