"""Visual editor for the conditions that determine whether a text rule matches."""
from copy import deepcopy
from dataclasses import asdict

from PySide6.QtCore import QSignalBlocker
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QDialog, QDialogButtonBox, QFormLayout, QFrame, QHBoxLayout,
    QListWidget, QPushButton, QVBoxLayout,
)

from gauge_model import (
    LOGIC_CONDITIONS, MAX_RULE_CONDITIONS, PRIMARY_INPUT, RulePredicate, SIGNALS, ValueRule,
    signal_format_guide,
)
from value_format_dialog import caption, number_input, signal_selector


class RuleLogicDialog(QDialog):
    def __init__(self, parent, rule, primary_signal, resolve):
        super().__init__(parent)
        self.setWindowTitle("Rule logic and input signals")
        self.resize(880, 560)
        self.draft = deepcopy(rule)
        if not self.draft.predicates:
            self.draft.predicates = [RulePredicate(PRIMARY_INPUT, rule.condition, rule.lower, rule.upper)]
        # Advanced conditions replace the original simple predicate. Keep the
        # legacy fields in a valid state even when opening an incomplete range.
        self.draft.condition, self.draft.lower, self.draft.upper = "==", 0, 0
        self.primary_signal, self.resolve = primary_signal, resolve
        self.busy = False
        layout = QVBoxLayout(self)
        layout.addWidget(caption("Choose the signals and conditions for this rule. Signals used here do not appear in the text unless you insert their tokens."))
        mode_row = QHBoxLayout()
        mode_row.addWidget(caption("Match"))
        self.logic = QComboBox()
        self.logic.addItem("All conditions (AND)", "All")
        self.logic.addItem("Any condition (OR)", "Any")
        self.logic.setCurrentIndex(self.logic.findData(self.draft.logic))
        self.logic.currentIndexChanged.connect(self.update_logic)
        mode_row.addWidget(self.logic)
        mode_row.addStretch()
        layout.addLayout(mode_row)

        body = QHBoxLayout()
        left = QVBoxLayout()
        left.addWidget(caption("Conditions"))
        self.conditions = QListWidget()
        self.conditions.currentRowChanged.connect(self.load_condition)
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

        panel = QFrame()
        panel.setObjectName("inspector")
        self.form = QFormLayout(panel)
        self.source = signal_selector(primary_signal)
        self.comparison = QComboBox()
        for key, title in LOGIC_CONDITIONS.items():
            self.comparison.addItem(title, key)
        self.reference_mode = QComboBox()
        self.reference_mode.addItem("Fixed value", "fixed")
        self.reference_mode.addItem("Another signal", "signal")
        self.reference = signal_selector(primary_signal)
        self.lower, self.upper = number_input(), number_input()
        self.negate = QCheckBox("Invert this condition (NOT)")
        self.source_guide = caption("", True)
        self.reference_guide = caption("", True)
        self.current = caption("", True)
        self.form.addRow("Input signal", self.source)
        self.form.addRow(self.source_guide)
        self.form.addRow("Condition", self.comparison)
        self.form.addRow("Compare with", self.reference_mode)
        self.form.addRow("Value / from", self.lower)
        self.form.addRow("Through", self.upper)
        self.form.addRow("Reference signal", self.reference)
        self.form.addRow(self.reference_guide)
        self.form.addRow(self.negate)
        self.form.addRow(self.current)
        for combo in (self.source, self.comparison, self.reference_mode, self.reference):
            combo.currentIndexChanged.connect(self.update_condition)
        self.source.lineEdit().editingFinished.connect(self.restore_signals)
        self.reference.lineEdit().editingFinished.connect(self.restore_signals)
        self.lower.valueChanged.connect(self.update_condition)
        self.upper.valueChanged.connect(self.update_condition)
        self.negate.toggled.connect(self.update_condition)
        body.addWidget(panel, 1)
        layout.addLayout(body, 1)
        layout.addWidget(caption("Primary input uses the gauge's multiplier and offset. Other signals use their recorded engineering units. "
                                 "Numeric comparisons require valid data, even when inverted. Use Has data / No data to test availability.", True))
        self.status = caption("")
        self.status.setStyleSheet("font-size: 19px; font-weight: 700; color: #58f0ca;")
        layout.addWidget(self.status)
        self.buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setText("Apply conditions")
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        layout.addWidget(self.buttons)
        self.refresh_conditions(0)

    def selected(self):
        row = self.conditions.currentRow()
        return self.draft.predicates[row] if 0 <= row < len(self.draft.predicates) else None

    def describe(self, condition):
        return ("Match · " if condition.matches(self.resolve) else "No match · ") + condition.describe(self.primary_signal)

    def refresh_conditions(self, row):
        with QSignalBlocker(self.conditions):
            self.conditions.clear()
            for predicate in self.draft.predicates:
                self.conditions.addItem(self.describe(predicate))
                self.conditions.item(self.conditions.count()-1).setToolTip(predicate.describe(self.primary_signal))
            self.conditions.setCurrentRow(min(row, len(self.draft.predicates)-1))
        self.load_condition(self.conditions.currentRow())
        self.add.setEnabled(len(self.draft.predicates) < MAX_RULE_CONDITIONS)
        self.remove.setEnabled(len(self.draft.predicates) > 1)
        self.refresh_preview()

    def load_condition(self, _):
        predicate = self.selected()
        if predicate is None:
            return
        self.busy = True
        self.source.setCurrentIndex(self.source.findData(predicate.source))
        self.comparison.setCurrentIndex(self.comparison.findData(predicate.condition))
        self.reference_mode.setCurrentIndex(self.reference_mode.findData("fixed" if predicate.reference is None else "signal"))
        self.reference.setCurrentIndex(self.reference.findData(predicate.reference or PRIMARY_INPUT))
        self.lower.setValue(predicate.lower)
        self.upper.setValue(predicate.upper)
        self.negate.setChecked(predicate.negate)
        self.busy = False
        self.update_guide()

    def restore_signals(self):
        predicate = self.selected()
        if predicate is not None:
            for combo, source in ((self.source, predicate.source), (self.reference, predicate.reference or PRIMARY_INPUT)):
                with QSignalBlocker(combo):
                    index = combo.findData(source)
                    combo.setCurrentIndex(index)
                    combo.setEditText(combo.itemText(index))

    def signal_key(self, source):
        return self.primary_signal if source == PRIMARY_INPUT else source

    def describe_value(self, source):
        value = self.resolve(source)
        unit = "(converted)" if source == PRIMARY_INPUT else SIGNALS[source].unit
        return "No data" if value is None else f"{value:g} {unit}".strip()

    def update_guide(self):
        predicate = self.selected()
        if predicate is None:
            return
        comparison = predicate.condition
        numeric = comparison not in ("available", "missing")
        reference = numeric and comparison != "between" and predicate.reference is not None
        self.form.setRowVisible(self.reference_mode, numeric and comparison != "between")
        self.form.setRowVisible(self.lower, numeric and not reference)
        self.form.setRowVisible(self.upper, comparison == "between")
        self.form.setRowVisible(self.reference, reference)
        self.form.setRowVisible(self.reference_guide, reference)
        self.source_guide.setText("Default: " + signal_format_guide(self.signal_key(predicate.source)))
        message = "Test input: " + self.describe_value(predicate.source)
        if reference:
            self.reference_guide.setText("Default: " + signal_format_guide(self.signal_key(predicate.reference)))
            message += "\nReference: " + self.describe_value(predicate.reference)
        message += "\nMatches" if predicate.matches(self.resolve) else "\nDoes not match"
        self.current.setText(message)

    def update_condition(self, *_):
        predicate = self.selected()
        if self.busy or predicate is None or self.source.currentData() is None:
            return
        predicate.source = self.source.currentData()
        predicate.condition = self.comparison.currentData()
        predicate.lower, predicate.upper = self.lower.value(), self.upper.value()
        predicate.reference = (self.reference.currentData() if self.reference_mode.currentData() == "signal" and
                               predicate.condition not in ("between", "available", "missing") else None)
        predicate.negate = self.negate.isChecked()
        self.conditions.currentItem().setText(self.describe(predicate))
        self.conditions.currentItem().setToolTip(predicate.describe(self.primary_signal))
        self.update_guide()
        self.refresh_preview()

    def update_logic(self, *_):
        self.draft.logic = self.logic.currentData()
        self.refresh_preview()

    def add_condition(self):
        if len(self.draft.predicates) < MAX_RULE_CONDITIONS:
            primary = self.resolve(PRIMARY_INPUT)
            self.draft.predicates.append(RulePredicate(lower=primary if primary is not None else 0))
            self.refresh_conditions(len(self.draft.predicates)-1)

    def remove_condition(self):
        row = self.conditions.currentRow()
        if row >= 0 and len(self.draft.predicates) > 1:
            del self.draft.predicates[row]
            self.refresh_conditions(row)

    def refresh_preview(self):
        try:
            ValueRule.from_dict(asdict(self.draft))
        except ValueError as error:
            self.status.setText(str(error))
            self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(False)
            return
        self.status.setText("Rule matches test inputs" if self.draft.matches_context(self.resolve) else "Rule does not match test inputs")
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(True)
