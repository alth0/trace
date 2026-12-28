"""Local smoke test of layout persistence, preview rendering and video formats."""
import json
from copy import deepcopy
from dataclasses import asdict
from pathlib import Path
import subprocess
import time
from unittest.mock import patch

from PySide6.QtCore import QEvent, QPointF, QRectF, Qt, QUrl
from PySide6.QtGui import QColor, QImage, QMouseEvent, QPainter
from PySide6.QtWidgets import QDialog, QDialogButtonBox

from model import Frame, Ride, WIDGETS, Widget, load_layout, preset, save_layout
from alignment import NO_GUIDES, alignment_rect, snap_move, snap_resize
from gauge_render import draw_gauge, text_alignment
from gauge_assets import import_image
from multisignal_dialog import EventFilterDialog, MultiSignalDialog
from text_style_dialog import TextStyleDialog
from gauge_model import (CUSTOM_FORMAT, ELEMENTS, PRIMARY_INPUT, SIGNALS, CustomValueFormat, GaugeDefinition, GaugeElement,
                         ValueRule, RulePredicate, TextPaint, TextStyle, TextStyleRule, EventCondition, EventFilter, MultiSignalText, TextBinding, bound_value, load_gauge, save_gauge,
                         signal_value, value_text, value_readout, create_race_module, rule_context)
from value_format_dialog import ValueFormatDialog
from rule_logic_dialog import RuleLogicDialog
from replay_lean_ekf.replay_lean_ekf import MT07_HEADER, MT07_LAYOUTS
from render import RED, TRACK, draw_layout, draw_widget, event_symbols, wheelie_artwork, widget_rect
import video_export
from video_export import EncodingError, ExportSettings, export_video, ffmpeg_path, windows_flags
from video_encoders import BACKENDS, CODEC_LABELS, EncoderProbe, encoder_label, probe_encoder


def check_compound_rules(builder, ride, directory, app):
    # Model-level tests use a frame whose secondary readings are independent of
    # the primary RPM. Hidden inputs influence the result without being rendered.
    mock = Frame(ride, 0, rpm=9800, gear=3, gps=115, vehicle={"aps": 90, "front": 116, "rear": 115, "starter": False})
    e = GaugeElement.create("value")
    e.bind("rpm")
    e.suffix = ""
    e.value_format = CUSTOM_FORMAT
    rule = ValueRule(output="SHIFT NOW", predicates=[
        RulePredicate(PRIMARY_INPUT, ">=", 9500),
        RulePredicate("aps", ">=", 80),
        RulePredicate("starter", "==", 1, negate=True),
    ], logic="All")
    e.custom_format = CustomValueFormat([rule], "{value}", "NO RPM")
    assert value_text(e, 9800, mock) == "SHIFT NOW"
    assert value_text(e, 9800, mock, {"aps": 30}) == "9800"
    assert value_text(e, 9800, mock, {"starter": True}) == "9800"
    assert value_text(e, 9800, mock, {"starter": None}) == "9800"  # NOT does not convert missing numeric data to true.
    assert value_text(e, None, mock) == "NO RPM"
    assert GaugeElement.from_dict(asdict(e)) == e
    legacy = {"condition": ">=", "lower": 100, "upper": 0, "output": "FAST"}
    assert ValueRule.from_dict(legacy).predicates == [] and ValueRule.from_dict(legacy).matches_context(rule_context(100))

    rule.logic = "Any"
    assert value_text(e, 5000, mock, {"starter": True}) == "SHIFT NOW"
    assert value_text(e, 5000, mock, {"aps": 5, "starter": True}) == "5000"
    rule.logic = "All"
    rule.predicates = [RulePredicate("front", ">", reference="rear"), RulePredicate("aps", "available")]
    rule.output = "SLIP · GEAR {gear}"
    assert value_text(e, None, mock) == "SLIP · GEAR 3"  # No primary RPM still permits a secondary-only match.
    assert value_text(e, 9800, mock, {"rear": 117}) == "9800"
    assert value_text(e, 9800, mock, {"front": None}) == "9800"
    rule.predicates = [RulePredicate("gps_valid", "missing")]
    rule.output = "GPS MISSING"
    assert value_text(e, 9800, mock, {"gps_valid": None}) == "GPS MISSING"
    assert value_text(e, 9800, mock, {"gps_valid": 0}) == "9800"
    rule.predicates = [RulePredicate("aps", "between", 30, 80)]
    rule.output = "GEAR {display_gear} / {rpm}"
    assert value_text(e, 9800, mock, {"aps": 30}) == "GEAR 3 / 9800"

    # Open the visual logic editor with the current recording. Test AND/OR and
    # changing a threshold to a reference signal, then apply to the value dialog.
    e = GaugeElement.create("value")
    e.bind("rpm")
    e.suffix = ""
    e.value_format = CUSTOM_FORMAT
    e.custom_format = CustomValueFormat([ValueRule(">", 9500, output="SHIFT NOW")], "{value}")
    frame = ride.frame(15)
    dialog = ValueFormatDialog(builder, e, frame)
    dialog.test_input.setValue(9800)
    dialog.test_signal.setCurrentIndex(dialog.test_signal.findData("aps"))
    dialog.test_input.setValue(90)
    dialog.test_signal.setCurrentIndex(dialog.test_signal.findData("starter"))
    dialog.test_input.setValue(0)
    resolve = rule_context(dialog.test_value(PRIMARY_INPUT), frame, dialog.test_overrides)
    logic = RuleLogicDialog(dialog, dialog.custom.rules[0], e.signal, resolve)
    logic.add_condition()
    logic.source.setCurrentIndex(logic.source.findData("aps"))
    logic.comparison.setCurrentIndex(logic.comparison.findData(">="))
    logic.lower.setValue(80)
    logic.add_condition()
    logic.source.setCurrentIndex(logic.source.findData("starter"))
    logic.comparison.setCurrentIndex(logic.comparison.findData("=="))
    logic.lower.setValue(1)
    logic.negate.setChecked(True)
    assert logic.status.text() == "Rule matches test inputs"
    logic.conditions.setCurrentRow(1)
    logic.lower.setValue(100)
    assert logic.status.text() == "Rule does not match test inputs"
    logic.logic.setCurrentIndex(logic.logic.findData("Any"))
    assert logic.status.text() == "Rule matches test inputs"
    logic.logic.setCurrentIndex(logic.logic.findData("All"))
    logic.lower.setValue(80)
    # Compare two signals temporarily, then return to the throttle threshold.
    logic.reference_mode.setCurrentIndex(logic.reference_mode.findData("signal"))
    logic.reference.setCurrentIndex(logic.reference.findData(PRIMARY_INPUT))
    assert logic.status.text() == "Rule does not match test inputs"
    logic.reference_mode.setCurrentIndex(logic.reference_mode.findData("fixed"))
    assert logic.status.text() == "Rule matches test inputs"
    logic.show()
    app.processEvents()
    assert logic.grab().save(str(directory / "rule-logic-editor.png"))
    logic.hide()
    with patch("rule_logic_dialog.RuleLogicDialog", return_value=logic), patch.object(logic, "exec", return_value=QDialog.DialogCode.Accepted):
        dialog.logic_edit.click()
    assert len(dialog.custom.rules[0].predicates) == 3 and dialog.preview_text.text() == "SHIFT NOW"
    dialog.test_signal.setCurrentIndex(dialog.test_signal.findData("aps"))
    dialog.test_input.setValue(50)
    assert dialog.preview_text.text() == "9800"
    dialog.test_input.setValue(90)
    assert dialog.preview_text.text() == "SHIFT NOW"
    dialog.output.setText("SHIFT · GEAR {gear}")
    assert dialog.preview_text.text() == f"SHIFT · GEAR {frame.gear}"
    dialog.show()
    app.processEvents()
    assert dialog.grab().save(str(directory / "compound-value-format.png"))
    dialog.use_current()
    assert not dialog.test_overrides and dialog.test_value(PRIMARY_INPUT) == bound_value(e, frame)
    dialog.reject()


def check_value_formats(builder, ride, directory, app):
    # Legacy JSON, templates, boundaries, first-match priority and missing data.
    e = GaugeElement.create("value")
    e.bind("roll")
    data = asdict(e)
    del data["custom_format"]
    assert GaugeElement.from_dict(data) == e
    e.value_format, e.suffix = CUSTOM_FORMAT, ""
    e.custom_format = CustomValueFormat([
        ValueRule("between", -.5, .5, "UPRIGHT"),
        ValueRule("<", 0, output="LEFT {abs}°"),
        ValueRule(">", 0, output="RIGHT {value}°"),
    ], "{default}", "NO ATTITUDE")
    assert value_text(e, -.5) == value_text(e, .5) == "UPRIGHT"
    assert value_text(e, -12.34) == "LEFT 12.3°" and value_text(e, 35) == "RIGHT 35.0°"
    assert value_text(e, None) == "NO ATTITUDE"
    assert GaugeElement.from_dict(asdict(e)) == e
    with patch.object(e, "custom_format", CustomValueFormat([ValueRule(output="")])):
        assert value_text(e, 0) == ""
    for key, inputs, outputs in (("gear", [0, 1, 7, 8], ["N", "1", "SHIFT", "—"]),
                                  ("starter", [0, 1], ["OFF", "ON"]),
                                  ("ekf_mode", range(4), ["INIT", "GYRO", "GRAVITY", "GPS"])):
        default = CustomValueFormat.for_signal(key)
        assert [default.render(v, key, 0) for v in inputs] == outputs

    # The dialog opens with editable mappings and displays the actual signal's guide.
    gear = GaugeElement.create("value")
    gear.bind("gear")
    gear.value_format = CUSTOM_FORMAT
    gear_dialog = ValueFormatDialog(builder, gear, ride.frame(0))
    assert gear_dialog.rules.count() == 8 and gear_dialog.preview_text.text() == "N"
    assert "0 → N" in gear_dialog.guide.text()
    gear_dialog.output.setText("NEUTRAL")
    assert gear_dialog.preview_text.text() == "NEUTRAL" and gear.custom_format is None
    gear_dialog.show()
    app.processEvents()
    assert gear_dialog.grab().save(str(directory / "value-format-gear.png"))
    gear_dialog.reject()

    lean_dialog = ValueFormatDialog(builder, e, ride.frame(15))
    lean_dialog.test_input.setValue(-25.5)
    assert lean_dialog.preview_text.text() == "LEFT 25.5°" and "Rule 2 matched" in lean_dialog.match.text()
    lean_dialog.rules.setCurrentRow(0)
    lean_dialog.lower.setValue(1)
    assert not lean_dialog.buttons.button(QDialogButtonBox.StandardButton.Ok).isEnabled()
    lean_dialog.lower.setValue(-.5)
    assert lean_dialog.buttons.button(QDialogButtonBox.StandardButton.Ok).isEnabled()
    lean_dialog.test_input.setValue(-.25)
    assert lean_dialog.preview_text.text() == "UPRIGHT"
    lean_dialog.move_rule(1)
    assert lean_dialog.preview_text.text() == "LEFT 0.2°"
    lean_dialog.move_rule(-1)
    assert lean_dialog.preview_text.text() == "UPRIGHT"
    lean_dialog.no_input.setChecked(True)
    assert lean_dialog.preview_text.text() == "NO ATTITUDE"
    lean_dialog.no_input.setChecked(False)
    lean_dialog.test_input.setValue(-25.5)
    lean_dialog.show()
    app.processEvents()
    assert lean_dialog.grab().save(str(directory / "value-format-rules.png"))
    lean_dialog.reject()

    # Apply through the Gauge Builder's format selector to the speed gauge,
    # which the existing test then saves and exports with pixel-exact alpha.
    selected = builder.element()
    builder.controls["value_format"].setCurrentIndex(builder.controls["value_format"].findData(CUSTOM_FORMAT))
    assert selected.value_format == CUSTOM_FORMAT and builder.format_edit.isVisible()
    assert "Number" in builder.format_hint.text()
    dialog = ValueFormatDialog(builder, selected, builder.frame())
    actual_input = bound_value(selected, builder.frame())
    assert abs(dialog.test_input.value()-actual_input) < 1e-6
    dialog.add_rule()
    dialog.condition.setCurrentIndex(dialog.condition.findData(">="))
    dialog.lower.setValue(0)
    dialog.output.setText("LIVE {value}")
    dialog.missing.setText("NO SPEED")
    assert dialog.preview_text.text().startswith("LIVE ") and dialog.preview_text.text().endswith(" mph")
    with patch("gauge_builder.ValueFormatDialog", return_value=dialog), patch.object(dialog, "exec", return_value=QDialog.DialogCode.Accepted):
        builder.format_edit.click()
    assert selected.custom_format == dialog.custom and value_text(selected, actual_input).startswith("LIVE ")
    assert value_text(selected, None) == "NO SPEED"
    assert "LIVE " in builder.live_value.text()
    # Rebinding keeps a user-defined rule set and updates the signal guide.
    rebound = deepcopy(selected)
    rebound.bind("gear")
    assert rebound.custom_format == selected.custom_format and rebound.value_format == CUSTOM_FORMAT
    # This selected layer is then converted into a multi-input text layer by
    # the existing export test, exercising the hidden gear predicate on video.
    selected.custom_format.rules[0].predicates = [RulePredicate(PRIMARY_INPUT, ">=", 0), RulePredicate("gear", ">=", 1)]
    assert value_text(selected, actual_input, builder.frame()).startswith("LIVE ")
    assert not value_text(selected, actual_input, builder.frame(), {"gear": 0}).startswith("LIVE ")


def check_text_colors(builder, ride, directory, app):
    frame = ride.frame(15)
    mock = Frame(ride, 0, rpm=9800, gear=3, gps=115, vehicle={"aps": 90})
    resolve = rule_context(50, mock)
    ramp = TextPaint("Value gradient", "#00ff00", "#ff0000", PRIMARY_INPUT, 0, 100)
    assert ramp.resolve(resolve,"#ffffff") == ("#808000",None)
    assert ramp.resolve(rule_context(None,mock),"#ffffff") == ("#ffffff",None)
    assert ramp.resolve(rule_context(200,mock),"#ffffff") == ("#ff0000",None)
    style = TextStyle(TextPaint("Solid","#00ff00"), [
        TextStyleRule(ValueRule(predicates=[RulePredicate("aps",">=",80),RulePredicate("rpm",">=",9500)]),
                      TextPaint("Text gradient","#ff0000","#0000ff")),
    ])
    assert style.resolve(3,mock,"#ffffff") == ("#ff0000","#0000ff")
    assert style.resolve(3,mock,"#ffffff",{"aps":20}) == ("#00ff00",None)
    definition = MultiSignalText("{speed}   |   GEAR {gear}   |   {rpm}",
                                 [TextBinding.for_signal("speed"),TextBinding.for_signal("gear"),TextBinding.for_signal("rpm")])
    definition.inputs[0].style = TextStyle(TextPaint("Solid","#58f0ca"))
    definition.inputs[1].style = style
    definition.inputs[2].style = TextStyle(TextPaint("Text gradient","#ffcc00","#ff3355"))
    assert MultiSignalText.from_dict(asdict(definition)) == definition
    runs = definition.styled_runs(mock,"#ffffff")
    assert runs[0][1] == "#58f0ca" and runs[1][1] == "#ffffff" and runs[2][1:] == ("#ff0000","#0000ff")
    dialog = MultiSignalDialog(builder,definition,frame)
    dialog.show()
    app.processEvents()
    assert dialog.grab().save(str(directory / "multi-signal-colors.png"))
    dialog.inputs.setCurrentRow(1)
    style_dialog = TextStyleDialog(dialog,dialog.binding(),frame,"#ffffff")
    style_dialog.test_signal.setCurrentIndex(style_dialog.test_signal.findData("aps"))
    style_dialog.test_value.setValue(90)
    style_dialog.test_signal.setCurrentIndex(style_dialog.test_signal.findData("rpm"))
    style_dialog.test_value.setValue(9800)
    assert "Color rule 1 matched" in style_dialog.status.text()
    style_dialog.rules.setCurrentRow(1)
    style_dialog.mode.setCurrentText("Value gradient")
    style_dialog.source.setCurrentIndex(style_dialog.source.findData("rpm"))
    style_dialog.minimum.setValue(0)
    style_dialog.maximum.setValue(12000)
    assert "Value gradient" in style_dialog.status.text()
    style_dialog.maximum.setValue(0)
    assert not style_dialog.buttons.button(QDialogButtonBox.StandardButton.Ok).isEnabled()
    style_dialog.maximum.setValue(12000)
    style_dialog.show()
    app.processEvents()
    assert style_dialog.grab().save(str(directory / "conditional-color-editor.png"))
    style_dialog.hide()
    with patch("multisignal_dialog.TextStyleDialog",return_value=style_dialog),patch.object(style_dialog,"exec",return_value=QDialog.DialogCode.Accepted):
        dialog.style_edit.click()
    assert dialog.binding().style == style_dialog.draft
    dialog.reject()

    # Inspect actual output pixels, including intermediate gradient colors.
    e = GaugeElement.create("multi_text")
    e.multi_text = definition
    e.x,e.y,e.w,e.h = 0,0,1,1
    e.font_size = 82
    gauge = GaugeDefinition("Multi signal colors",1000,180,[e])
    image = QImage(1000,180,QImage.Format.Format_RGBA8888)
    image.fill(0)
    painter = QPainter(image)
    try:
        draw_gauge(painter,gauge,mock)
    finally:
        painter.end()
    pixels = bytes(image.constBits())
    opaque = {tuple(pixels[i:i+3]) for i in range(0,len(pixels),4) if pixels[i+3] == 255}
    assert (88,240,202) in opaque and (243,251,255) in opaque
    assert any(r>100 and b>100 and g<20 for r,g,b in opaque), "Missing red-blue intermediate gradient pixels"
    assert image.save(str(directory / "styled-text.png"))


def check_multisignal_media(builder, ride, directory, app):
    frame = ride.frame(15)
    definition = MultiSignalText("{speed} | GEAR {gear} | {rpm}", [TextBinding.for_signal("speed"),
                                                                   TextBinding.for_signal("gear"), TextBinding.for_signal("rpm")])
    reading = definition.render(frame)
    assert "km/h" in reading and f"GEAR {frame.gear}" in reading and "rpm" in reading
    partial = Frame(ride, 0, gear=0)
    assert definition.render(partial) == "— | GEAR N | —"
    definition.inputs[1].value_format = CUSTOM_FORMAT
    definition.inputs[1].custom_format = CustomValueFormat([ValueRule(lower=0, output="NEUTRAL")])
    assert "NEUTRAL" in definition.render(partial)
    assert MultiSignalText.from_dict(asdict(definition)) == definition
    dialog = MultiSignalDialog(builder, definition, frame)
    assert dialog.preview.text() == definition.render(frame)
    dialog.add_input()
    assert len(dialog.draft.inputs) == 4
    old = dialog.binding().alias
    dialog.alias.setText("extra")
    dialog.rename_input()
    assert "{extra}" in dialog.template.toPlainText() and "{"+old+"}" not in dialog.template.toPlainText()
    dialog.remove_input()
    assert len(dialog.draft.inputs) == 3 and "{extra}" not in dialog.template.toPlainText()
    dialog.template.setPlainText("{speed}  |  GEAR {gear}  |  {rpm}")
    dialog.inputs.setCurrentRow(0)
    dialog.show()
    app.processEvents()
    assert dialog.grab().save(str(directory / "multi-signal-editor.png"))
    dialog.reject()

    # Convert the selected single value without losing its geometry or per-input rules.
    original = builder.element()
    before = (original.x, original.y, original.w, original.h, original.rotation, original.opacity)
    combined = MultiSignalText("{speed} | {gear}", [TextBinding.from_element(original, "speed"), TextBinding.for_signal("gear")])
    combined.inputs[0].style = TextStyle(TextPaint("Text gradient", "#58f0ca", "#6088ff"))
    combined.inputs[1].style = TextStyle(TextPaint("Solid","#65f5a1"), [
        TextStyleRule(ValueRule(predicates=[RulePredicate("time",">=",15.03)]),TextPaint("Solid","#ff576e"))])
    conversion = MultiSignalDialog(builder, combined, frame)
    with patch("gauge_builder.MultiSignalDialog", return_value=conversion), patch.object(conversion, "exec", return_value=QDialog.DialogCode.Accepted):
        builder.multisignal_edit.click()
    assert original.kind == "multi_text" and original.multi_text.inputs[0].custom_format is not None
    assert (original.x, original.y, original.w, original.h, original.rotation, original.opacity) == before
    assert f"| {frame.gear}" in original.multi_text.render(frame)

    # Import genuine raster and vector assets. The two event gates exercise AND,
    # OR, unavailable data, marker timing and a deterministic replay threshold.
    svg_path = directory / "event-icon.svg"
    svg_path.write_text('<svg xmlns="http://www.w3.org/2000/svg" width="120" height="80" viewBox="0 0 120 80"><rect x="2" y="2" width="116" height="76" rx="12" fill="#ef5266"/><path fill="white" d="M60 10 L32 43 H55 L49 70 L88 31 H66 Z"/></svg>', encoding="utf-8")
    png_path = directory / "event-icon.png"
    raster = QImage(60, 40, QImage.Format.Format_RGBA8888)
    raster.fill(QColor("#27c5ab"))
    assert raster.save(str(png_path))
    svg, png = import_image(svg_path), import_image(png_path)
    svg_path.unlink()
    png_path.unlink()
    image = GaugeElement.create("image")
    image.image_asset = svg
    image.x, image.y, image.w, image.h = .72, .04, .20, .30
    image.event_filter = EventFilter("All", [EventCondition("time", ">=", 15.03), EventCondition("gear", "==", frame.gear)])
    assert not image.event_filter.matches(frame) and image.event_filter.matches(ride.frame(15.05))
    assert EventFilter("Any", [EventCondition("rpm", ">", 99999), EventCondition("gear", "==", frame.gear)]).matches(frame)
    assert EventFilter("All", [EventCondition("rpm", "missing")]).matches(partial)
    assert not EventFilter("All", [EventCondition("rpm", ">=", 0)]).matches(partial)
    assert not EventFilter("All", [EventCondition("rpm", "missing")]).matches(ride.frame(-1))
    with patch.object(ride, "recorded_marker_times", [15]):
        marker = EventFilter("All", [EventCondition("recorded_marker", "==", 1)])
        assert marker.matches(ride.frame(15.5)) and not marker.matches(ride.frame(16.1))

    event_dialog = EventFilterDialog(builder, image.event_filter, frame)
    assert event_dialog.status.text() == "Hidden at this time"
    event_dialog.mode.setCurrentIndex(event_dialog.mode.findData("Any"))
    assert event_dialog.status.text() == "Visible at this time"
    event_dialog.mode.setCurrentIndex(event_dialog.mode.findData("All"))
    event_dialog.conditions.setCurrentRow(1)
    event_dialog.show()
    app.processEvents()
    assert event_dialog.grab().save(str(directory / "image-event-editor.png"))
    event_dialog.reject()

    raster_layer = GaugeElement.create("image")
    raster_layer.image_asset = png
    raster_layer.x, raster_layer.y, raster_layer.w, raster_layer.h = .02, .04, .16, .26
    raster_layer.image_fit = "Contain"
    raster_layer.event_filter = EventFilter("All", [EventCondition("time", ">=", 15.03)])
    isolated = GaugeDefinition("Event artwork", 640, 300, [image, raster_layer])

    def render_at(t, preview_inactive=False):
        pixels = QImage(640, 300, QImage.Format.Format_RGBA8888)
        pixels.fill(0)
        painter = QPainter(pixels)
        try:
            draw_gauge(painter, isolated, ride.frame(t), preview_inactive)
        finally:
            painter.end()
        return pixels

    hidden = render_at(15)
    active = render_at(15.05)
    assert not any(bytes(hidden.constBits()))
    preview_active = render_at(15, True)
    assert bytes(active.constBits()) == bytes(preview_active.constBits())
    assert active.pixelColor(525, 50).alpha() == 255 and active.pixelColor(60, 50).alpha() == 255
    saved = directory / "embedded-media.json"
    save_gauge(saved, isolated)
    assert load_gauge(saved) == isolated
    assert active.save(str(directory / "event-artwork.png"))
    builder.gauge.elements.extend([image, raster_layer])
    builder.select(len(builder.gauge.elements)-2)
    builder.refresh_layers()
    builder.preview_inactive.setChecked(True)
    app.processEvents()
    assert builder.studio.grab().save(str(directory / "event-gauge-preview.png"))
    builder.preview_inactive.setChecked(False)


def check_track_layout(directory, ride):
    # Check holds with forward and backward seeks, a long shift, stale data and
    # loss of the previous gear. The stored raw gear remains available for rules.
    shifts = Ride({"name": "Shift timing", "duration": 5, "details": "", "markers": [], "engine": [
        [0, 4100, 3], [.2, 4200, 7], [.4, 4200, 7], [.6, 4200, 7], [.8, 4200, 7],
        [1.0, 4200, 7], [1.2, 4200, 7], [1.4, 4200, 7], [1.5, 4000, 4],
        [1.6, 4100, 7], [1.8, 3900, 5], [2.4, None, None], [2.5, 3500, 7],
        [3.0, 3500, 6], [3.1, 3500, 7], [3.9, 3500, 7],
    ]})
    expected = [(1.8,5), (.4,3), (1.2,3), (1.21,None), (1.5,4), (1.7,4), (2.31,None),
                (2.5,None), (3.15,6), (3.65,None), (3.95,None), (0,3), (4.8,None)]
    for t, gear in expected:
        assert shifts.frame(t).display_gear == gear, (t, gear, shifts.frame(t).display_gear)
    assert signal_value(shifts.frame(.4), "gear") == 7
    assert signal_value(shifts.frame(.4), "display_gear") == 3
    legacy = create_race_module("gear")
    legacy.bind("gear")
    assert bound_value(legacy, shifts.frame(.4)) == 3
    legacy.value_format = CUSTOM_FORMAT
    assert bound_value(legacy, shifts.frame(.4)) == 7

    def render_widget(widget, frame, width, height):
        image = QImage(width, height, QImage.Format.Format_RGBA8888)
        image.fill(0)
        painter = QPainter(image)
        try:
            draw_widget(painter, widget, frame, QRectF(0,0,width,height))
        finally:
            painter.end()
        return image

    gear = Widget("gear",0,0,1,1)
    before = render_widget(gear, shifts.frame(0), 190,190)
    during = render_widget(gear, shifts.frame(.4), 190,190)
    after_timeout = render_widget(gear, shifts.frame(1.21), 190,190)
    assert bytes(before.constBits()) == bytes(during.constBits())
    assert bytes(during.constBits()) != bytes(after_timeout.constBits())

    widgets = preset("Track")
    canvas = QRectF(0,0,1920,1080)
    boxes = {widget.kind: widget_rect(widget, canvas) for widget in widgets}
    assert set(boxes) == {"speed", "gear", "rpm_bar", "lean", "gg", "map", "symbols"}
    for a, first in enumerate(boxes.values()):
        assert .05*canvas.width()-1e-6 <= first.left() <= first.right() <= .95*canvas.width()+1e-6
        assert .05*canvas.height()-1e-6 <= first.top() <= first.bottom() <= .95*canvas.height()+1e-6
        for b, second in enumerate(boxes.values()):
            if a != b:
                assert not first.intersects(second)
    assert abs(boxes["speed"].top()-boxes["gear"].top()) < 1e-6
    assert abs(boxes["speed"].bottom()-boxes["gear"].bottom()) < 1e-6
    assert abs(boxes["rpm_bar"].right()-boxes["gear"].right()) < 1e-6
    assert abs(boxes["lean"].bottom()-boxes["gg"].bottom()) < 1e-6
    assert abs(boxes["lean"].right()-boxes["map"].right()) < 1e-6
    image = QImage(1440,810,QImage.Format.Format_RGBA8888)
    image.fill(QColor("#172731"))
    painter = QPainter(image)
    try:
        draw_layout(painter, widgets, ride, 15, QRectF(0,0,1440,810))
    finally:
        painter.end()
    assert image.save(str(directory / "track-layout.png"))

    symbols = Widget.create("symbols")
    symbols.x, symbols.y, symbols.w, symbols.h = 0,0,1,1
    inactive = Frame(ride, 0)
    starter = Frame(ride, 0, vehicle={"starter": True})
    lift = Frame(ride, 0, wheelie=True)
    both = Frame(ride, 0, vehicle={"starter": True}, wheelie=True)
    assert event_symbols(inactive) == [] and event_symbols(starter) == ["starter"]
    assert event_symbols(lift) == ["wheelie"] and event_symbols(both) == ["starter", "wheelie"]
    empty = render_widget(symbols, inactive, 248,88)
    assert not any(bytes(empty.constBits()))
    only_starter = render_widget(symbols, starter,248,88)
    only_lift = render_widget(symbols, lift,248,88)
    assert only_starter.pixelColor(10,18).alpha() == 255 and only_starter.pixelColor(140,18).alpha() == 0
    assert only_lift.pixelColor(10,18).alpha() == 0 and only_lift.pixelColor(140,18).alpha() == 255
    icon_image = render_widget(symbols, both,496,176)
    assert icon_image.save(str(directory / "event-symbols.png"))
    artwork = wheelie_artwork()
    assert artwork.hasAlphaChannel() and artwork.width() >= 1100 and artwork.height() >= 989
    assert artwork.pixelColor(0,0).alpha() == 0
    # Pixels inside the right tile must include both the new dark silhouette
    # and accent-colored transparent cutouts.
    dark_pixels = sum(1 for x in range(276,470) for y in range(16,119)
                      if max(icon_image.pixelColor(x,y).red(), icon_image.pixelColor(x,y).green(),
                             icon_image.pixelColor(x,y).blue()) < 30 and icon_image.pixelColor(x,y).alpha() > 200)
    assert dark_pixels > 1500
    assert any(icon_image.pixelColor(x,y) == QColor("#000000") for x in range(50,130) for y in range(12,100))
    assert signal_value(ride.frame(15), "satellites") == 12
    assert signal_value(ride.frame(15), "altitude") == 410
    map_widget = Widget("map",0,0,1,1)
    gps = render_widget(map_widget, ride.frame(15),420,318)
    unavailable = render_widget(map_widget, shifts.frame(0),420,318)
    assert bytes(gps.constBits()) != bytes(unavailable.constBits())
    assert gps.save(str(directory / "gps-card.png"))


def check_alignment(studio, directory, app):
    # Screen-space geometry checks, including rotations, hidden peers and resize constraints.
    canvas = QRectF(30, 40, 1000, 500)
    reference = GaugeElement("shape", x=.15, y=.24, w=.20, h=.20)
    moving = GaugeElement("shape", x=.354, y=.244, w=.12, h=.28)
    gx, gy = snap_move(moving, [reference, moving], canvas)
    assert abs(moving.x-.35) < 1e-8 and abs(moving.y-.24) < 1e-8
    assert abs(gx-380) < 1e-8 and abs(gy-160) < 1e-8
    reference.visible = False
    moving.x, moving.y = .354, .244
    assert snap_move(moving, [reference, moving], canvas) == NO_GUIDES
    reference.visible = True
    reference.rotation = 90
    rotated = alignment_rect(reference, canvas)
    moving.x, moving.y = (rotated.right()-canvas.x()+3)/canvas.width(), .60
    gx, _ = snap_move(moving, [reference, moving], canvas)
    assert abs(gx-rotated.right()) < 1e-8
    moving.x, moving.y, moving.w, moving.h = .1, .1, .396, .394
    gx, gy = snap_resize(moving, [moving], canvas, .01)
    assert abs(moving.x+moving.w-.5) < 1e-8 and abs(moving.y+moving.h-.5) < 1e-8
    assert gx == canvas.center().x() and gy == canvas.center().y()

    def mouse(view, kind, position, modifiers=Qt.KeyboardModifier.NoModifier):
        press = kind == QEvent.Type.MouseButtonPress
        release = kind == QEvent.Type.MouseButtonRelease
        event = QMouseEvent(kind, position, position,
                            Qt.MouseButton.LeftButton if press or release else Qt.MouseButton.NoButton,
                            Qt.MouseButton.NoButton if release else Qt.MouseButton.LeftButton, modifiers)
        app.sendEvent(view, event)
        app.processEvents()

    studio.resize(1530, 930)
    studio.show()
    builder = studio.gauge_builder
    studio.tabs.setCurrentWidget(builder)
    builder.set_definition(GaugeDefinition("Text alignment", 1000, 500, [
        GaugeElement("label", "Large text", text="SPEED", x=.08, y=.20, w=.32, h=.32, font_size=80),
        GaugeElement("label", "Small text", text="RPM", x=.60, y=.60, w=.20, h=.19, font_size=35),
    ]))
    app.processEvents()
    view = builder.canvas
    canvas = view.canvas()
    first, second = builder.gauge.elements
    text_ref = lambda e: text_alignment(e, builder.frame(), builder.gauge, canvas)
    first_baseline, second_baseline = text_ref(first)[1], text_ref(second)[1]
    start = widget_rect(second, canvas).center()
    end = start+QPointF(0, first_baseline-second_baseline+2)
    mouse(view, QEvent.Type.MouseButtonPress, start)
    mouse(view, QEvent.Type.MouseMove, end)
    assert abs(text_ref(second)[1]-first_baseline) < 1e-6
    assert abs(view.alignment_guides[1]-first_baseline) < 1e-6
    assert studio.grab().save(str(directory / "alignment-text.png"))
    mouse(view, QEvent.Type.MouseMove, end, Qt.KeyboardModifier.ControlModifier)
    assert abs(text_ref(second)[1]-first_baseline-2) < 1e-6
    assert view.alignment_guides == NO_GUIDES
    mouse(view, QEvent.Type.MouseMove, end)
    mouse(view, QEvent.Type.MouseButtonRelease, end)
    assert view.alignment_guides == NO_GUIDES

    # The Studio uses the same snapping engine and draws the guides above its overlays.
    studio.tabs.setCurrentIndex(0)
    studio.widgets = [Widget("speed", .12, .15, .20, .20), Widget("gear", .64, .62, .14, .20)]
    studio.selection = 1
    studio.refresh_layers()
    app.processEvents()
    view = studio.preview
    canvas = view.canvas()
    first, second = studio.widgets
    start = widget_rect(second, canvas).center()
    end = start+QPointF((first.x-second.x)*canvas.width()+3, (first.y+first.h-second.y)*canvas.height()+2)
    mouse(view, QEvent.Type.MouseButtonPress, start)
    mouse(view, QEvent.Type.MouseMove, end)
    assert abs(second.x-first.x) < 1e-6 and abs(second.y-first.y-first.h) < 1e-6
    assert all(guide is not None for guide in view.alignment_guides)
    assert studio.grab().save(str(directory / "alignment-overlay.png"))
    mouse(view, QEvent.Type.MouseButtonRelease, end)
    assert view.alignment_guides == NO_GUIDES
    studio.snapping.setChecked(False)
    start = widget_rect(second, canvas).center()
    mouse(view, QEvent.Type.MouseButtonPress, start)
    mouse(view, QEvent.Type.MouseMove, start+QPointF(3, 2))
    assert view.alignment_guides == NO_GUIDES
    assert abs(second.x-first.x-3/canvas.width()) < 1e-6
    mouse(view, QEvent.Type.MouseButtonRelease, start+QPointF(3, 2))


def run(directory, app):
    from overlay_builder import ExportDialog, Studio

    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    ride = Ride.sample()
    check_track_layout(directory, ride)
    assert ride.frame(0).gear == 0
    moving = ride.frame(15)
    speed = moving.speed("Auto")[0]
    ratios = (8.4, 11.5, 14.5, 17.5, 20.2, 22.6)
    assert moving.gear in range(1, 7) and speed > 50
    assert abs(moving.rpm - speed * 1000 / ratios[moving.gear - 1]) < 10
    assert any(frame[1].get("brake") is True for frame in ride.tracks["vehicle"].rows)
    assert ride.frame(18).vehicle["decel"] > 0
    assert ride.frame(ride.duration + 1).rpm is None
    assert ride.frame(-1).speed("Auto")[0] is None
    assert ride.wheelies
    layout_file = directory / "layout.json"
    widgets = preset("Track")
    save_layout(layout_file, widgets, 12.5, "1080p")
    loaded, offset, resolution = load_layout(layout_file)
    assert loaded == widgets and offset == 12.5 and resolution == "1080p"

    studio = Studio()
    studio.resize(1530, 930)
    studio.seek(18)
    studio.show()
    app.processEvents()
    studio.grab().save(str(directory / "editor.png"))
    studio.add_widget("race_hud")
    assert len(studio.widgets) == len(widgets) + 1
    assert studio.widgets[studio.selection].kind == "race_hud"
    assert studio.speed_source.isEnabled() and studio.maximum.isEnabled() and studio.redline.isEnabled()
    studio.duplicate()
    studio.set_property("rotation", 10)
    assert studio.widgets[studio.selection].rotation == 10
    studio.delete()
    target = studio.widgets[studio.selection]
    original_geometry = (target.x, target.y, target.w, target.h, target.rotation, target.opacity)
    studio.race_checks["decel"].setChecked(False)
    assert target.hidden_race_modules == ["decel"]
    app.processEvents()
    studio.grab().save(str(directory / "race-quick.png"))
    save_layout(layout_file, [target], 0, "1080p")
    assert load_layout(layout_file)[0][0].hidden_race_modules == ["decel"]
    builder = studio.gauge_builder
    studio.custom_edit.click()
    assert studio.tabs.currentWidget() is builder and len(builder.gauge.elements) == 9
    roles = {e.module: i for i, e in enumerate(builder.gauge.elements) if e.kind == "race_module"}
    assert set(roles) == {"chassis", "gear", "rpm_strip", "speed", "rpm_readout", "lean", "throttle", "decel"}
    decel_item = builder.layers.item(len(builder.gauge.elements)-1-roles["decel"])
    assert decel_item.checkState() == Qt.CheckState.Unchecked
    decel_item.setCheckState(Qt.CheckState.Checked)
    assert builder.gauge.elements[roles["decel"]].visible
    decel_item.setCheckState(Qt.CheckState.Unchecked)
    assert not builder.gauge.elements[roles["decel"]].visible
    builder.select(roles["speed"])
    builder.controls["signal"].setCurrentIndex(builder.controls["signal"].findData("gps_speed"))
    assert builder.element().signal == "gps_speed"
    builder.controls["value_scale"].setValue(.621371)
    builder.set_property("suffix", "mph")
    builder.refresh_inspector()
    builder.seek(18)
    app.processEvents()
    studio.grab().save(str(directory / "race-modules.png"))
    builder.update_overlay()
    assert target.kind == "custom" and target.gauge.elements[roles["speed"]].signal == "gps_speed"
    assert not target.hidden_race_modules
    assert (target.x, target.y, target.w, target.h, target.rotation, target.opacity) == original_geometry
    assert not target.gauge.elements[roles["decel"]].visible
    modular_file = directory / "modular-race-hud.json"
    save_gauge(modular_file, target.gauge)
    assert load_gauge(modular_file) == target.gauge
    modular_layout = [deepcopy(target)]
    race_speed = modular_layout[0].gauge.elements[roles["speed"]]
    race_speed.value_format = CUSTOM_FORMAT
    race_speed.custom_format = CustomValueFormat([ValueRule(output="S {value} G{gear}",
        predicates=[RulePredicate("gear", ">=", 1)])])
    assert value_readout(race_speed, 50, ride.frame(18)).startswith("S ")
    save_layout(layout_file, modular_layout, 0, "1080p")
    assert load_layout(layout_file)[0] == modular_layout
    builder.example()
    builder.seek(15)
    builder.select(2)
    app.processEvents()
    studio.grab().save(str(directory / "gauge-builder.png"))
    assert signal_value(ride.frame(15), "altitude") == 410
    assert signal_value(ride.frame(15), "satellites") == 12
    assert signal_value(ride.frame(15), "accel_z") is not None
    assert signal_value(ride.frame(15), "north_speed") is not None
    assert signal_value(ride.frame(ride.duration+1), "rpm") is None
    raw_only = directory / "raw-only.mlog"
    raw_only.write_bytes(MT07_HEADER + b"".join(bytes([2])+MT07_LAYOUTS[2].pack(t, 4096, 0, 0, 0, 0, 0)
                                                for t in (0, 100, 200)))
    raw_ride = Ride.open(raw_only)
    assert raw_ride.duration == .2 and signal_value(raw_ride.frame(.1), "accel_x") == 1
    assert signal_value(raw_ride.frame(.1), "rpm") is None
    builder.controls["signal"].setCurrentIndex(builder.controls["signal"].findData("front"))
    builder.controls["value_scale"].setValue(.621371)
    builder.controls["suffix"].setText(" mph")
    builder.set_property("suffix", " mph")
    assert builder.element().signal == "front"
    assert abs(bound_value(builder.element(), ride.frame(15))-signal_value(ride.frame(15), "front")*.621371) < .001
    check_value_formats(builder, ride, directory, app)
    check_compound_rules(builder, ride, directory, app)
    check_text_colors(builder, ride, directory, app)
    check_multisignal_media(builder, ride, directory, app)
    custom_file = directory / "custom-gauge.json"
    save_gauge(custom_file, builder.gauge)
    assert load_gauge(custom_file) == builder.gauge
    builder.add_overlay()
    placed = studio.widgets[studio.selection]
    assert placed.kind == "custom" and placed.gauge is not builder.gauge
    builder.edit_selected()
    builder.gauge.name = "My speed gauge"
    builder.name.setText(builder.gauge.name)
    builder.update_overlay()
    assert placed.gauge.name == "My speed gauge"
    custom_layout = [deepcopy(placed)]
    save_layout(layout_file, custom_layout, 0, "1080p")
    assert load_layout(layout_file)[0] == custom_layout
    custom_layout[0].x, custom_layout[0].y, custom_layout[0].w, custom_layout[0].h = .12, .5, .76, .46
    studio.close()
    app.processEvents()

    # Draw every widget once to cover the same renderer used by FFmpeg.
    montage = []
    for i, kind in enumerate(WIDGETS):
        x, y = i%4, i//4
        montage.append(Widget(kind, x*.25+.008, y*.25+.008, .234, .234))
    image = QImage(1920, 1080, QImage.Format.Format_RGBA8888)
    image.fill(QColor("#081018"))
    painter = QPainter(image)
    try:
        draw_layout(painter, montage, ride, 18, QRectF(0,0,1920,1080))
    finally:
        painter.end()
    assert image.save(str(directory / "widgets.png"))
    gauge_elements = []
    for i, kind in enumerate(ELEMENTS):
        e = GaugeElement.create(kind)
        rows = (len(ELEMENTS)+3)//4
        e.x, e.y, e.w, e.h = (i%4)*.25+.006, (i//4)/rows+.006, .238, 1/rows-.012
        gauge_elements.append(e)
    gallery = Widget("custom", 0, 0, 1, 1, gauge=GaugeDefinition("All elements", 960, 540, gauge_elements), panel=False)
    gallery_image = QImage(960, 540, QImage.Format.Format_RGBA8888)
    gallery_image.fill(0)
    painter = QPainter(gallery_image)
    try:
        draw_widget(painter, gallery, ride.frame(15), QRectF(0, 0, 960, 540))
    finally:
        painter.end()
    assert gallery_image.save(str(directory / "gauge-elements.png"))

    race_layout = preset("Race HUD")
    assert len(race_layout) == 1 and race_layout[0].kind == "race_hud"
    save_layout(layout_file, race_layout, 0, "1080p")
    assert load_layout(layout_file)[0] == race_layout
    race = Widget.create("race_hud")
    race.x, race.y, race.w, race.h = 0, 0, 1, 1
    mock = Frame(ride, 0, rpm=8650, gear=4, gps=116, roll=32,
                 vehicle={"front": 116, "aps": 68, "decel": 0.0})
    def race_frame(widget=race):
        preview = QImage(1400, 320, QImage.Format.Format_RGBA8888)
        preview.fill(0)
        painter = QPainter(preview)
        try:
            draw_widget(painter, widget, mock, QRectF(0, 0, 1400, 320))
        finally:
            painter.end()
        return preview
    concept = race_frame()
    editable = deepcopy(race)
    editable.kind, editable.gauge, editable.panel = "custom", deepcopy(race.editable_gauge()), False
    editable_preview = race_frame(editable)
    assert bytes(editable_preview.constBits()) == bytes(concept.constBits()), "Opening modules must preserve the default appearance"
    rail = next(e for e in editable.gauge.elements if e.kind == "race_module" and e.module == "rpm_strip")
    rail.visible = False
    assert race_frame(editable).pixelColor(430, 70) != QColor(race.color), "Hidden module must not render"
    rail.visible = True
    assert concept.save(str(directory / "race-hud.png"))
    assert concept.pixelColor(430, 70) == QColor(race.color)
    assert concept.pixelColor(1254, 70) == QColor(TRACK)
    mock.rpm = 10499
    below = race_frame()
    assert below.pixelColor(430, 70) == QColor(race.color)
    assert below.pixelColor(1254, 70) == QColor(TRACK)
    mock.rpm = 11000
    above = race_frame()
    assert above.pixelColor(430, 70) == QColor(race.color)
    assert above.pixelColor(1254, 70) == QColor(RED)
    assert above.save(str(directory / "race-hud-redline.png"))
    mock.rpm = None
    mock.gear = None
    mock.gps = None
    mock.roll = None
    mock.vehicle = None
    unavailable = race_frame()
    assert unavailable.pixelColor(430, 70) == QColor(TRACK)
    assert unavailable.pixelColor(1254, 70) == QColor(TRACK)

    ffmpeg = str(ffmpeg_path())
    video = directory / "source.mp4"
    subprocess.run([ffmpeg, "-y", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30",
                    "-f", "lavfi", "-i", "anullsrc=r=48000:cl=stereo", "-t", "1.5", "-c:v", "libx264",
                    "-pix_fmt", "yuv420p", "-c:a", "aac", str(video)], check=True, creationflags=windows_flags())
    preview_studio = Studio()
    preview_studio.video = video.resolve()
    preview_studio.audio.setMuted(True)
    preview_studio.player.setSource(QUrl.fromLocalFile(str(video.resolve())))
    preview_studio.player.play()
    deadline = time.monotonic() + 8
    while preview_studio.preview.image.isNull() and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(.025)
    assert not preview_studio.preview.image.isNull(), "Video preview did not decode a frame: " + preview_studio.player.errorString()
    assert preview_studio.player.duration() > 0
    preview_studio.close()
    app.processEvents()
    transparent = directory / "transparent.mov"
    composite = directory / "composited.mp4"
    used = export_video(ExportSettings(transparent, None, True, 640, 360, 30, 0, 1, 15, "png", "cpu"), race_layout, ride)
    assert used == "CPU · QuickTime PNG"
    # Exercise automatic fallback even on a PC with working hardware.
    # Simulate the encoder becoming unavailable after its initialization test,
    # and verify that the real software encoder completes the same export.
    actual_encode = video_export._encode
    def fake_probe(codec, backend, *_):
        return EncoderProbe(codec, backend, backend == "nvidia", "Synthetic hardware test")
    def fail_hardware(settings, layout, sample, backend, progress, cancel):
        if backend == "nvidia":
            raise EncodingError("Synthetic GPU failure after initialization")
        return actual_encode(settings, layout, sample, backend, progress, cancel)
    messages = []
    with patch.object(video_export, "probe_encoder", side_effect=fake_probe), patch.object(video_export, "_encode", side_effect=fail_hardware):
        used = export_video(ExportSettings(composite, video, False, 640, 360, 60, .2, 1.2, 15),
                            widgets, ride, status=messages.append)
    assert used == encoder_label("h264", "cpu") and any("Fallback" in message for message in messages)
    raw = subprocess.check_output([ffmpeg, "-v", "error", "-i", str(transparent), "-pix_fmt", "rgba",
                                   "-f", "rawvideo", "pipe:1"], creationflags=windows_flags())
    frame_bytes = 640*360*4
    assert len(raw) == frame_bytes*30
    assert raw[3] == 0 and max(raw[3::4]) == 255, "Transparent export must retain actual alpha"
    expected = QImage(640, 360, QImage.Format.Format_RGBA8888)
    for index in range(30):
        expected.fill(0)
        painter = QPainter(expected)
        try:
            draw_layout(painter, race_layout, ride, 15+index/30, QRectF(0, 0, 640, 360))
        finally:
            painter.end()
        begin = index*frame_bytes
        assert raw[begin:begin+frame_bytes] == bytes(expected.constBits()), f"PNG frame {index} did not preserve RGBA exactly"
    custom_output = directory / "custom-gauge.mov"
    export_video(ExportSettings(custom_output, None, True, 640, 360, 30, 0, .1, 15, "png", "cpu"), custom_layout, ride)
    custom_raw = subprocess.check_output([ffmpeg, "-v", "error", "-i", str(custom_output),
                                         "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1"], creationflags=windows_flags())
    custom_image = QImage(640, 360, QImage.Format.Format_RGBA8888)
    assert len(custom_raw) == 3*frame_bytes
    for index in range(3):
        custom_image.fill(0)
        painter = QPainter(custom_image)
        try:
            draw_layout(painter, custom_layout, ride, 15+index/30, QRectF(0, 0, 640, 360))
        finally:
            painter.end()
        assert custom_raw[index*frame_bytes:(index+1)*frame_bytes] == bytes(custom_image.constBits())
    assert max(custom_raw[3::4]) == 255
    assert custom_raw[:frame_bytes] != custom_raw[frame_bytes:2*frame_bytes]
    assert custom_image.save(str(directory / "custom-gauge.png"))
    png_metadata = subprocess.run([ffmpeg, "-hide_banner", "-i", str(transparent)], capture_output=True,
                                  text=True, creationflags=windows_flags()).stderr
    assert "Video: png" in png_metadata and "rgba" in png_metadata and "30 fps" in png_metadata
    probe = subprocess.run([ffmpeg, "-hide_banner", "-i", str(composite)], capture_output=True,
                           text=True, creationflags=windows_flags())
    assert "Video: h264" in probe.stderr and "60 fps" in probe.stderr and "Audio: aac" in probe.stderr
    cpu_hevc = directory / "cpu-hevc.mp4"
    export_video(ExportSettings(cpu_hevc, video, False, 640, 360, 30, 0, .3, 15, "hevc", "cpu"), widgets, ride)
    metadata = subprocess.run([ffmpeg, "-hide_banner", "-i", str(cpu_hevc)], capture_output=True,
                              text=True, creationflags=windows_flags()).stderr
    assert "Video: hevc" in metadata and "Audio: aac" in metadata

    probes = {}
    hardware_exports = []
    for codec in CODEC_LABELS:
        for backend in BACKENDS[:-1]:
            result = probe_encoder(codec, backend, 640, 360, 60)
            probes[(codec, backend)] = result
            if not result.available:
                continue
            output = directory / f"{backend}-{codec}.mp4"
            used = export_video(ExportSettings(output, video, False, 640, 360, 60, 0, .3, 15, codec, backend), widgets, ride)
            assert used == encoder_label(codec, backend)
            metadata = subprocess.run([ffmpeg, "-hide_banner", "-i", str(output)], capture_output=True,
                                      text=True, creationflags=windows_flags()).stderr
            assert f"Video: {codec}" in metadata and "60 fps" in metadata and "Audio: aac" in metadata
            hardware_exports.append(used)

    automatic = directory / "automatic.mp4"
    automatic_encoder = export_video(ExportSettings(automatic, video, False, 640, 360, 60, 0, .3, 15), modular_layout, ride)
    expected_backend = next((backend for backend in BACKENDS[:-1] if probes[("h264", backend)].available), "cpu")
    assert automatic_encoder == encoder_label("h264", expected_backend)

    studio = Studio()
    deadline = time.monotonic() + 85
    while studio.encoder_probe.isRunning() and time.monotonic() < deadline:
        app.processEvents()
        time.sleep(.025)
    app.processEvents()
    assert not studio.encoder_probe.isRunning() and len(studio.encoder_results) == 6, "Startup hardware detection did not finish"
    studio.video = video
    dialog = ExportDialog(studio)
    for codec in CODEC_LABELS:
        dialog.format.setCurrentIndex(dialog.format.findData(codec))
        assert dialog.encoder.currentData() == "auto"
        for backend in BACKENDS[:-1]:
            index = dialog.encoder.findData(backend)
            assert dialog.encoder.model().item(index).isEnabled() == studio.encoder_results[(codec, backend)].available
        assert dialog.encoder.model().item(dialog.encoder.findData("cpu")).isEnabled()
    dialog.format.setCurrentIndex(dialog.format.findData("png"))
    assert not dialog.encoder.isEnabled() and dialog.encoder.currentData() == "cpu"
    dialog.format.setCurrentIndex(dialog.format.findData("h264"))
    dialog.show()
    app.processEvents()
    dialog.grab().save(str(directory / "encoder-dialog.png"))
    dialog.reject()
    check_alignment(studio, directory, app)
    studio.close()
    app.processEvents()
    (directory / "result.json").write_text(json.dumps({"passed": True, "conditional_text_colors": True, "compound_value_rules": True, "compact_track": True, "gear_hold": True, "event_symbols": True, "gps_card": True, "multi_signal_text": True, "event_images": True, "custom_value_format": True, "alignment_snapping": True, "widgets": len(WIDGETS), "race_hud_redline": True, "race_hud_modules": True, "race_quick_visibility": True, "custom_gauge": True, "custom_signals": len(SIGNALS), "raw_only": True,
        "video_preview": True, "transparent_alpha": True, "transparent_codec": "png", "rgba_exact": True,
        "composited_audio": True, "fps": 60,
        "cpu_hevc": True, "automatic_cpu_fallback": True,
        "hardware_exports": hardware_exports, "automatic_encoder": automatic_encoder,
        "hardware_detection": {f"{backend}-{codec}": {"available": result.available, "detail": result.detail}
                               for (codec, backend), result in probes.items()}}, indent=2), encoding="utf-8")
