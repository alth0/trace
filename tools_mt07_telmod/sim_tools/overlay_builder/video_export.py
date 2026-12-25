"""Export an RGBA widget layer with FFmpeg using the same Qt painter as preview."""
from dataclasses import dataclass
import math
import os
from pathlib import Path
import subprocess
import tempfile
import threading

from PySide6.QtCore import QRectF
from PySide6.QtGui import QImage, QPainter

from render import draw_layout
from video_encoders import (BACKENDS, ENCODER_NAMES, encoder_args, encoder_label,
                            ffmpeg_path, probe_encoder, windows_flags)


RESOLUTIONS = {"720p": (1280, 720), "1080p": (1920, 1080), "1440p": (2560, 1440),
               "4K": (3840, 2160), "Portrait 1080p": (1080, 1920)}


@dataclass(frozen=True)
class ExportSettings:
    destination: Path
    video: Path | None
    transparent: bool
    width: int
    height: int
    fps: int
    start: float
    end: float
    offset: float
    codec: str = "h264"
    encoder: str = "auto"


class EncodingError(RuntimeError):
    pass


def export_video(settings, widgets, ride, progress=lambda *_: None, cancel=None, status=lambda *_: None):
    """Export with the requested encoder; automatic mode retries on hardware failure."""
    cancel = cancel or threading.Event()
    if not settings.transparent and (settings.video is None or not settings.video.is_file()):
        raise ValueError("Choose a video to composite, or export a transparent overlay")
    if settings.end <= settings.start or settings.start < 0:
        raise ValueError("Export end must be after the start")
    if settings.video and settings.destination.resolve() == settings.video.resolve():
        raise ValueError("Choose an output path different from the source video")
    if settings.transparent:
        status("Encoding with CPU · QuickTime PNG")
        _encode(settings, widgets, ride, "cpu", progress, cancel)
        return "CPU · QuickTime PNG"
    if settings.codec not in ENCODER_NAMES or settings.encoder not in ("auto", *BACKENDS):
        raise ValueError("Unknown codec or encoder")
    candidates = BACKENDS if settings.encoder == "auto" else (settings.encoder,)
    failures = []
    for backend in candidates:
        if cancel.is_set():
            raise InterruptedError("Export cancelled")
        name = encoder_label(settings.codec, backend)
        if backend != "cpu":
            status(f"Testing {name} at {settings.width}×{settings.height}, {settings.fps} fps…")
            result = probe_encoder(settings.codec, backend, settings.width, settings.height, settings.fps, cancel)
            if not result.available:
                if settings.encoder != "auto":
                    raise EncodingError(f"{name} is unavailable at the requested output settings.\n{result.detail}")
                failures.append(f"{name}: {result.detail}")
                continue
        prefix = "Fallback to " if failures and backend == "cpu" else "Encoding with "
        status(prefix + name)
        try:
            _encode(settings, widgets, ride, backend, progress, cancel)
            return name
        except EncodingError as error:
            if settings.encoder != "auto" or backend == "cpu":
                raise
            failures.append(f"{name}: {error}")
            status(f"{name} failed. Trying the next available encoder…")
            progress(0, 1)
    raise EncodingError("No encoder could export the video.\n" + "\n".join(failures))


def _encode(settings, widgets, ride, backend, progress, cancel):
    width, height, fps = settings.width, settings.height, settings.fps
    frame_count = max(1, math.ceil((settings.end-settings.start)*fps-1e-8))
    duration = frame_count/fps
    destination = settings.destination
    # Keep a partial encode beside the destination; only replace a completed file.
    fd, filename = tempfile.mkstemp(prefix=".mt07-export-", suffix=destination.suffix,
                                    dir=destination.parent)
    os.close(fd)
    temporary = Path(filename)
    args = [str(ffmpeg_path()), "-hide_banner", "-loglevel", "error", "-nostdin", "-y",
            "-f", "rawvideo", "-pix_fmt", "rgba", "-video_size", f"{width}x{height}",
            "-framerate", str(fps), "-i", "pipe:0"]
    if settings.transparent:
        args += ["-an", "-c:v", "png", "-pix_fmt", "rgba",
                 "-compression_level", "3", "-pred", "mixed", "-threads", "4"]
    else:
        args += ["-ss", f"{settings.start:.6f}", "-i", str(settings.video),
                 "-filter_complex",
                 f"[1:v]scale={width}:{height}:force_original_aspect_ratio=decrease:force_divisible_by=2,"
                 f"pad={width}:{height}:(ow-iw)/2:(oh-ih)/2,setsar=1,fps={fps}[base];"
                 "[base][0:v]overlay=shortest=1:format=auto[v]",
                 "-map", "[v]", "-map", "1:a?", *encoder_args(settings.codec, backend),
                 "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart"]
        if settings.codec == "hevc":
            args += ["-tag:v", "hvc1"]
    args += ["-t", f"{duration:.6f}", str(temporary)]
    image = QImage(width, height, QImage.Format.Format_RGBA8888)
    if image.isNull():
        temporary.unlink(missing_ok=True)
        raise MemoryError("Could not allocate the export canvas")
    canvas = QRectF(0, 0, width, height)
    process = None
    try:
        with tempfile.TemporaryFile() as errors:
            process = subprocess.Popen(args, stdin=subprocess.PIPE, stderr=errors,
                                       stdout=subprocess.DEVNULL, creationflags=windows_flags())
            sent = 0
            try:
                for index in range(frame_count):
                    if cancel.is_set():
                        raise InterruptedError("Export cancelled")
                    image.fill(0)
                    painter = QPainter(image)
                    try:
                        draw_layout(painter, widgets, ride, settings.start + index/fps + settings.offset, canvas)
                    finally:
                        painter.end()
                    process.stdin.write(image.constBits())
                    sent += 1
                    if index % max(1, fps//4) == 0:
                        progress(index+1, frame_count)
                process.stdin.close()
                while True:
                    if cancel.is_set():
                        raise InterruptedError("Export cancelled")
                    try:
                        process.wait(timeout=.25)
                        break
                    except subprocess.TimeoutExpired:
                        pass
            except BrokenPipeError:
                process.wait(timeout=10)
            if process.returncode:
                errors.seek(0)
                raise EncodingError(errors.read().decode("utf-8", "replace").strip() or
                                   f"FFmpeg exited with code {process.returncode}")
            if sent < frame_count:
                raise RuntimeError("The video ended before the requested export range finished")
            if temporary.stat().st_size == 0:
                raise EncodingError("FFmpeg produced an empty file")
        os.replace(temporary, destination)
        progress(frame_count, frame_count)
    finally:
        if process and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        if process and process.stdin and not process.stdin.closed:
            try:
                process.stdin.close()
            except BrokenPipeError:
                pass
        temporary.unlink(missing_ok=True)
