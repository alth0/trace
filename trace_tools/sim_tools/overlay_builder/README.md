# TRACE Studio

The Windows overlay editor uses the same MotoLog v1 parser and recorded CAN
validity masks as the replay dashboard. Its Qt painter renders the preview
and every exported frame.

## Editing a ride

1. Launch `dist/trace-studio.exe`. The built-in sample is ready to preview.
2. Select **Open MotoLog** and choose a ride recording. **Open video** loads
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
   The **Track** preset aligns speed and gear above the RPM bar at lower left,
   groups G-G and lean at lower right and places the expanded GPS route card
   at upper right. Its route, fix type, satellite count, GPS speed, altitude,
   coordinates and velocity accuracy share a single panel. The separate
   **Event symbols** widget displays a black lightning bolt while the starter
   is active and a wheelie pictogram while a wheelie is detected. Inactive
   symbols are transparent. Each widget remains independently movable.
   Gear readouts retain the last valid gear for up to one second of continuous
   between-gears readings. Missing or stale engine data display a dash. The
   **Engine · Gear (held during shift)** signal is available in Gauge Builder;
   **Engine · Gear (raw)** retains the original logged values for custom rules.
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

### Multi-signal text and event-driven images

Add a **Multi-signal text** layer or select a Live value layer and choose
**Combine signals**. Each input has a named token, its own signal, format
(including custom value rules), precision, multiplier, offset and unit.
Insert tokens into a text template, such as `{speed} | GEAR {gear} | {rpm}`.
The dialog previews the template at the current recording time.
Choose an input and press **Text colors and conditions** to assign its own
appearance. Inherit uses the layer color, Solid applies a fixed color,
Text gradient blends horizontally across the input's text, and Value gradient
interpolates between two colors using a selected signal and numeric range.
Add ordered color rules with the same AND/OR/NOT conditions and hidden signal
comparisons as custom value rules. The first matching color rule overrides
the default paint. Other inputs and literal template text remain independent.
Test any signal in the color editor and preview the result before applying.
Colors, gradients and rules are stored in the gauge/layout JSON. Missing
inputs display their own missing-data value. Use the existing text settings
and alignment guides to position the resulting layer. Its optional warning
threshold applies to the first input after conversion.

Add an **Image / SVG** layer and choose a local SVG, PNG, JPEG, WebP, BMP or
GIF image (static frame). The file is embedded in the gauge/layout JSON;
move or delete the original file without losing the imported artwork.
SVGs must be self-contained. SVG rendering stays vector-based at export
resolution. Choose Contain, Cover or Stretch to fit the layer bounds.

**Visibility conditions** are available on every gauge layer. Select
signals and comparisons, with **All (AND)** or **Any (OR)** logic.
For example, show an SVG when RPM is at least 10,500, when wheelie is 1,
or when GNSS velocity validity has no data. Numeric comparisons require
valid input. **Session · Recorded marker (1 s)** stays active for one second
after a recorded marker. Conditions are evaluated at the current replay
timestamp, so scrubbing and video export produce the same visibility.
Use **Preview inactive layers** to position event-driven artwork in the
editor even when the conditions are false. This checkbox is editor-only.

### Custom live value formats

Select a **Live value** layer (or a Race HUD section with a value readout).
Its **Value format** selector displays the selected signal's default format
and examples. Select **Custom rules**, then **Edit value rules** to create
ordered comparisons for specific values, thresholds or inclusive ranges.
The first matching rule supplies the display text. **Otherwise** determines
the output when none matches, and **No input** handles missing or stale data.
Rules compare the value after the input multiplier and offset.
Open **Edit logic & signals** to build compound rules. Choose **All conditions
(AND)** or **Any condition (OR)**, then add conditions on the primary input
or any telemetry signal. Invert individual conditions with **NOT**. A condition
can compare against a fixed number, an inclusive range, another signal, or
test data availability. Other signals use their recorded engineering units;
numeric comparisons with missing data never match, even with NOT. A rule using
other signals can still match when the primary input is unavailable.
The ordered rule list supplies first-match arbitration between rules, so
multiple AND groups with the same output can also express OR between groups.
Use the **Test signal** selector to override any signal independently; all
others use the recorded values. Hidden condition inputs need no text tokens.
Insert a token such as `{rpm}`, `{gear}` or `{gps_speed}` to display another
signal's default formatting (without its unit), if desired.

Type literal text or insert `{value}` (formatted number), `{abs}` (absolute
number), or `{default}` (the selected signal's original format and precision).
For example, comparisons on signed lean can display `LEFT {abs}°` below zero
and `RIGHT {value}°` above zero. Blank output hides the live text reading.
The ordinary live value prefix and suffix still apply to nonblank readings;
clear the suffix if the rule already includes units. Missing inputs omit the
ordinary suffix. Race HUD section labels and units have their own properties.
**Use signal defaults** loads the default mapping for the chosen input,
including editable gear, on/off and EKF states. Preview any hypothetical
input, test missing data, or use the current recording value before applying.
Custom mappings are stored in the gauge and layout JSON and are retained if
you change the input signal. The default guide updates to the new signal.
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
and inferred or recomputed wheelie metrics. Core samples the accelerometer at ±8 g and the gyroscope at ±500 °/s.
It rescales gyroscope readings to ±1000 °/s for BLE and MotoLog storage.
Studio uses the recorded scales. You can also select the integer counts stored in the file. Unavailable or stale signals display a dash or an empty
meter. Battery voltage is not a recorded field in MotoLog v1.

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
python -m pip install -r trace_tools/sim_tools/requirements-build.txt
python trace_tools/sim_tools/build_windows.py --only overlay_builder
```

Use the shared packager's `--cc` option to specify a MinGW-w64 compiler.
The portable Windows x64 `dist/` directory includes Qt, Python, FFmpeg and
the production replay engine. Keep the entire directory when copying
the application to another PC.

To run from source:

```powershell
python trace_tools/sim_tools/overlay_builder/overlay_builder.py --cc "C:/cygwin64/bin/x86_64-w64-mingw32-gcc.exe"
```


The `brake` signal represents inferred braking and is suitable for custom text or event visibility. It uses the firmware result when available and the replay hysteresis otherwise. The `decel` signal remains the numeric wheel-speed deceleration. Set Warning enabled and threshold 10500 on a 12000 RPM value or segmented bar to highlight the redline zone.
