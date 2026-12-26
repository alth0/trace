"""Local smoke test of layout persistence, preview rendering and video formats."""
import json
from copy import deepcopy
from pathlib import Path
import subprocess
import time
from unittest.mock import patch

from PySide6.QtCore import QEvent, QPointF, QRectF, Qt, QUrl
from PySide6.QtGui import QColor, QImage, QMouseEvent, QPainter

from model import Frame, Ride, WIDGETS, Widget, load_layout, preset, save_layout
from alignment import NO_GUIDES, alignment_rect, snap_move, snap_resize
from gauge_render import text_alignment
from gauge_model import ELEMENTS, SIGNALS, GaugeDefinition, GaugeElement, bound_value, load_gauge, save_gauge, signal_value
from replay_lean_ekf.replay_lean_ekf import MT07_HEADER, MT07_LAYOUTS
from render import RED, TRACK, draw_layout, draw_widget, widget_rect
import video_export
from video_export import EncodingError, ExportSettings, export_video, ffmpeg_path, windows_flags
from video_encoders import BACKENDS, CODEC_LABELS, EncoderProbe, encoder_label, probe_encoder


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
    assert ride.frame(0).gear == 0
    assert ride.frame(15).gear == 4 and ride.frame(15).speed("Auto")[0] > 50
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
    raw_only = directory / "raw-only.mt07"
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
    custom_raw = subprocess.check_output([ffmpeg, "-v", "error", "-i", str(custom_output), "-frames:v", "1",
                                         "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1"], creationflags=windows_flags())
    custom_image = QImage(640, 360, QImage.Format.Format_RGBA8888)
    custom_image.fill(0)
    painter = QPainter(custom_image)
    try:
        draw_layout(painter, custom_layout, ride, 15, QRectF(0, 0, 640, 360))
    finally:
        painter.end()
    assert custom_raw == bytes(custom_image.constBits()) and max(custom_raw[3::4]) == 255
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
    (directory / "result.json").write_text(json.dumps({"passed": True, "alignment_snapping": True, "widgets": len(WIDGETS), "race_hud_redline": True, "race_hud_modules": True, "race_quick_visibility": True, "custom_gauge": True, "custom_signals": len(SIGNALS), "raw_only": True,
        "video_preview": True, "transparent_alpha": True, "transparent_codec": "png", "rgba_exact": True,
        "composited_audio": True, "fps": 60,
        "cpu_hevc": True, "automatic_cpu_fallback": True,
        "hardware_exports": hardware_exports, "automatic_encoder": automatic_encoder,
        "hardware_detection": {f"{backend}-{codec}": {"available": result.available, "detail": result.detail}
                               for (codec, backend), result in probes.items()}}, indent=2), encoding="utf-8")
