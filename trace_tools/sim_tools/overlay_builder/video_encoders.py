"""Discover and configure the FFmpeg encoders available on this Windows PC."""
from dataclasses import dataclass
import os
from pathlib import Path
import subprocess
import sys
import threading
import time


BACKENDS = ("nvidia", "amd", "intel", "cpu")
BACKEND_LABELS = {
    "nvidia": "NVIDIA NVENC",
    "amd": "AMD AMF",
    "intel": "Intel Quick Sync",
    "cpu": "CPU",
}
CODEC_LABELS = {"h264": "H.264", "hevc": "H.265 / HEVC"}
ENCODER_NAMES = {
    "h264": {"nvidia": "h264_nvenc", "amd": "h264_amf", "intel": "h264_qsv", "cpu": "libx264"},
    "hevc": {"nvidia": "hevc_nvenc", "amd": "hevc_amf", "intel": "hevc_qsv", "cpu": "libx265"},
}


def ffmpeg_path():
    if getattr(sys, "frozen", False):
        executable = Path(sys.executable).with_name("ffmpeg.exe")
        if executable.is_file():
            return executable
        raise FileNotFoundError("Bundled ffmpeg.exe is missing from this distribution")
    import imageio_ffmpeg
    return Path(imageio_ffmpeg.get_ffmpeg_exe())


def windows_flags():
    return subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0


def encoder_label(codec, backend):
    return f"{BACKEND_LABELS[backend]} · {CODEC_LABELS[codec]} ({ENCODER_NAMES[codec][backend]})"


def encoder_args(codec, backend):
    """Use a quality-oriented 8-bit 4:2:0 configuration for each backend."""
    args = ["-c:v", ENCODER_NAMES[codec][backend]]
    if backend == "nvidia":
        args += ["-preset", "p4", "-tune", "hq", "-rc", "vbr", "-cq", "19", "-b:v", "0"]
    elif backend == "amd":
        args += ["-usage", "transcoding", "-quality", "quality", "-rc", "cqp",
                 "-qp_i", "18", "-qp_p", "20"]
    elif backend == "intel":
        args += ["-preset", "medium", "-global_quality", "20"]
    else:
        args += ["-preset", "fast", "-crf", "18" if codec == "h264" else "20"]
    # QSV expects NV12 for software-frame input. The other hardware encoders
    # accept it as well; the encoder performs the upload to the chosen GPU.
    args += ["-pix_fmt", "yuv420p" if backend == "cpu" else "nv12"]
    return args


@dataclass(frozen=True)
class EncoderProbe:
    codec: str
    backend: str
    available: bool
    detail: str


def probe_encoder(codec, backend, width=640, height=360, fps=30, cancel=None, timeout=12):
    """Encode six synthetic frames, exchanging real data with the driver.

    An advertised encoder may still be unusable because the GPU, driver,
    session, requested frame size, or frame rate is unsupported.
    """
    cancel = cancel or threading.Event()
    if cancel.is_set():
        raise InterruptedError("Encoder detection cancelled")
    count = 6
    try:
        command = [
            str(ffmpeg_path()), "-hide_banner", "-loglevel", "error", "-nostdin",
            "-f", "lavfi", "-i", f"color=c=black:s={width}x{height}:r={fps}",
            "-frames:v", str(count), "-an",
            *encoder_args(codec, backend), "-progress", "pipe:1", "-nostats", "-f", "null", "-",
        ]
        process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True, encoding="utf-8",
                                   errors="replace", creationflags=windows_flags())
    except OSError as error:
        return EncoderProbe(codec, backend, False, str(error))
    try:
        deadline = time.monotonic() + timeout
        while True:
            if cancel.is_set():
                raise InterruptedError("Encoder detection cancelled")
            try:
                output, errors = process.communicate(timeout=.2)
                break
            except subprocess.TimeoutExpired:
                if time.monotonic() >= deadline:
                    return EncoderProbe(codec, backend, False, "Hardware encoder test timed out")
        frames = [int(line[6:]) for line in output.splitlines()
                  if line.startswith("frame=") and line[6:].strip().isdigit()]
        if process.returncode == 0 and max(frames, default=0) >= count:
            return EncoderProbe(codec, backend, True, f"Test encode passed at {width}×{height}, {fps} fps")
        detail = errors.strip() or f"FFmpeg exited with {process.returncode} after encoding {max(frames, default=0)} frames"
        return EncoderProbe(codec, backend, False, detail)
    finally:
        if process.poll() is None:
            process.kill()
            process.communicate()
