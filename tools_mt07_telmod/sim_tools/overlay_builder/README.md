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
   Street and Race HUD widgets allow front wheel, rear wheel, GPS or automatic speed.
   Auto prefers front wheel, then rear wheel, then GPS.
6. Save a JSON layout for future rides. The layout stores normalized
   geometry, style, output canvas and synchronization offset.
   The **Race HUD** widget and matching preset combine gear, speed, RPM,
   lean angle, throttle grip and DECEL into one movable cluster.
   The illuminated tachometer is a single accent color below the configurable
   redline (10,500 RPM by default), with red illumination above it.
   The regular widget inspector has quick visibility checkboxes for the seven
   telemetry sections. Select **Edit Race HUD modules** to open its chassis, gear, shift-light rail,
   speed, RPM, lean, throttle, DECEL and lower separator as separate layers
   in Gauge Builder. Check or uncheck layers to show or hide them, drag or
   resize, change a module's input signal, colors, unit, threshold or text,
   and add or duplicate sections. **Update selected overlay** stores the
   customized cluster as one editable gauge, preserving its outer placement
   and opacity. The **Race HUD** template restores the original arrangement.
7. Select the output canvas (720p, 1080p, 1440p, 4K or portrait), then
   **Export video**. Specify a start/end range and 30 or 60 FPS.

## Custom Gauge Builder

Open the **Gauge Builder** tab or choose Custom gauge from the widget
library. Compose a gauge from independently placed text labels, live
values, horizontal/vertical bars, arcs, needle gauges, status indicators,
shapes and lines. Select an input signal from the searchable dropdown.
The editor uses the currently loaded MT07 recording, with a separate
preview timeline and a button to match the Studio cursor.

Each element has its own geometry, rotation and opacity. Numeric values
support units, prefixes, precision and formatting. Each bound signal
also has an input multiplier and offset for custom unit conversions. Meters have adjustable
ranges, threshold colors, segment counts or sweep angles and tick marks.
Live numeric values can also change text color at a threshold.
Text, active and inactive colors, fonts, stroke widths, shape and alignment
are configurable. Drag or resize elements on the canvas, then use the layer
controls for duplication and ordering.

Both editor canvases have **Snap to alignment** enabled by default. While
dragging, magenta alignment guides appear when a layer snaps to canvas or
visible layer edges or centers. Gauge Builder also aligns unrotated
single-line labels and live values by their rendered text edges and
baseline, even when font sizes differ. Ordinary unrotated resizing snaps
the bottom-right handle to guides. Hold **Ctrl** while dragging to bypass
snapping, or clear the checkbox for free placement. Shift-resizing retains
aspect-ratio control, and arrow keys still nudge the selected layer.
Guides are editor-only and are never drawn into exports.

**Save gauge** exports a reusable gauge JSON file. **Add to overlay**
creates an independent widget, embedding the gauge definition in the
normal saved Studio layout. To change one already placed, select it in
Studio and press **Edit custom gauge**, then **Update selected overlay**.

Signals include RPM, gear, wheel and GPS speeds, throttle, DECEL, CAN
temperatures and modes, attitude, G-forces, recorded IMU and GNSS inputs,
and inferred or recomputed wheelie metrics. IMU values use the stock
±8g and ±1000°/s ranges, because MT07LOG v1 does not store the sensor
configuration. Exact raw IMU counts are also selectable. Unavailable or stale signals display a dash or an empty
meter. Battery voltage is not a recorded field in MT07LOG v1.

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
