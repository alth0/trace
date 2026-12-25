# MT-07 Overlay Studio

The Windows overlay editor uses the same MT07LOG v1 parser and recorded CAN
validity masks as the replay dashboard. Its Qt painter renders the preview
and every exported frame.

## Editing a ride

1. Launch `dist/mt07-overlay.exe`. The built-in sample is ready to preview.
2. Select **Open .mt07** and choose a ride recording. **Open video** loads
   an optional onboard video. The format is independent of the video file.
3. Use playback and the timeline to find a recognizable event in the video.
   Adjust **Telemetry offset** in seconds. A positive offset samples later
   telemetry, using `telemetry_time = video_time + offset`. The ±100 ms
   buttons provide quick fine adjustment. Jump to a recorded ride event with
   the event selector.
4. Choose a preset or add individual widgets. Drag to position, drag the
   lower-right corner to resize, or adjust geometry and rotation in the
   inspector. Shift while resizing keeps the original aspect ratio. Arrow
   keys nudge a selected widget and Delete removes it.
5. Customize opacity, panel color, accent, text color, font and text scale.
   RPM widgets have configurable maximum and redline values. Speed and
   Street widgets allow front wheel, rear wheel, GPS or automatic speed.
   Auto prefers front wheel, then rear wheel, then GPS.
6. Save a JSON layout for future rides. The layout stores normalized
   geometry, style, output canvas and synchronization offset.
7. Select the output canvas (720p, 1080p, 1440p, 4K or portrait), then
   **Export video**. Specify a start/end range and 30 or 60 FPS.

## Export

Composited H.264 or H.265/HEVC MP4 fits the source video into the selected
canvas and retains its audio when available. Choose **Automatic** to select
a working hardware encoder, or select NVIDIA NVENC, AMD AMF, Intel Quick
Sync or CPU explicitly. The encoder selector reports the result of a short
real startup encode for each GPU vendor and codec. Each hardware export is
tested again at its requested resolution and frame rate. Automatic attempts
available GPU encoders in NVIDIA, AMD, Intel order and falls back to CPU
encoding if needed. Explicit hardware selections report an error if the
requested encoder cannot run. The actual encoder is shown during export
and in the completion message.

The Qt widget renderer, video compositing and transparent PNG export use
the CPU. H.264/HEVC hardware encoding uploads the composited frames to the
selected vendor's default GPU, and requires a compatible installed GPU
driver. All hardware and CPU options use FFmpeg's bundled encoders.

Transparent MOV uses lossless QuickTime PNG, preserving every 8-bit
RGBA pixel and its alpha channel. Transparent exports also work
without an input video. All exports are rendered offline, so large 4K
exports may take longer than their playback duration.

The overlay renderer interpolates continuous values between nearby samples
and holds discrete gear/mode values until their freshness timeout.
Unavailable telemetry shows a dash. The wheelie metrics use the replay
parser's inferred events for recorded attitude; **Recompute EKF** runs the
production C engine on a capture containing IMU and GNSS velocity data.
CAN-only and raw captures may lack some of the data required by widgets.

## Build from source

From the repository root, using the existing desktop-tool build environment:

```powershell
python -m pip install -r tools_mt07_telmod/sim_tools/requirements-build.txt
python tools_mt07_telmod/sim_tools/build_windows.py --only overlay_builder
```

Use the shared packager's `--cc` option to specify a MinGW-w64 compiler.
The portable Windows x64 `dist/` directory includes Qt, Python, FFmpeg and
the production replay engine. Keep the entire directory when copying
the application to another PC.

To run from source:

```powershell
python tools_mt07_telmod/sim_tools/overlay_builder/overlay_builder.py --cc "C:/cygwin64/bin/x86_64-w64-mingw32-gcc.exe"
```
