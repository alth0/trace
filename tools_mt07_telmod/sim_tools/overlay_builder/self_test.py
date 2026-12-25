"""Local smoke test of layout persistence, preview rendering and video formats."""
import json
from pathlib import Path
import subprocess
import time
from unittest.mock import patch

from PySide6.QtCore import QRectF, QUrl
from PySide6.QtGui import QColor, QImage, QPainter

from model import Ride, WIDGETS, Widget, load_layout, preset, save_layout
from render import draw_layout
import video_export
from video_export import EncodingError, ExportSettings, export_video, ffmpeg_path, windows_flags
from video_encoders import BACKENDS, CODEC_LABELS, EncoderProbe, encoder_label, probe_encoder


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
    studio.add_widget("gear")
    assert len(studio.widgets) == len(widgets) + 1
    studio.duplicate()
    studio.set_property("rotation", 10)
    assert studio.widgets[studio.selection].rotation == 10
    studio.delete()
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
    used = export_video(ExportSettings(transparent, None, True, 640, 360, 30, 0, 1, 15, "png", "cpu"), widgets, ride)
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
            draw_layout(painter, widgets, ride, 15+index/30, QRectF(0, 0, 640, 360))
        finally:
            painter.end()
        begin = index*frame_bytes
        assert raw[begin:begin+frame_bytes] == bytes(expected.constBits()), f"PNG frame {index} did not preserve RGBA exactly"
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
    automatic_encoder = export_video(ExportSettings(automatic, video, False, 640, 360, 60, 0, .3, 15), widgets, ride)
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
    studio.close()
    app.processEvents()
    (directory / "result.json").write_text(json.dumps({"passed": True, "widgets": len(WIDGETS),
        "video_preview": True, "transparent_alpha": True, "transparent_codec": "png", "rgba_exact": True,
        "composited_audio": True, "fps": 60,
        "cpu_hevc": True, "automatic_cpu_fallback": True,
        "hardware_exports": hardware_exports, "automatic_encoder": automatic_encoder,
        "hardware_detection": {f"{backend}-{codec}": {"available": result.available, "detail": result.detail}
                               for (codec, backend), result in probes.items()}}, indent=2), encoding="utf-8")
