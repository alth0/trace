# MT-07 Telemetry Replay

From `firmware_mt07_telmod`, run `python tools/replay_dashboard.py`. The app
opens on localhost and works offline. Pass a capture path to open it at
startup, or start with the built-in sample and download its `.mt07` file.

- **Open capture** supports Android MT07LOG v1, recorder CSV, nRF Connect text
  and existing EKF replay CSV. Processed CSV uses `time_s` with optional
  `roll_deg`, `pitch_deg`, `aiding`, `speed_kmh`, `latitude_deg`,
  `longitude_deg`, `longitudinal_g`, `lateral_g` and `marked` columns.
- **EKF replay** compiles this checkout’s C filter with MinGW-w64 GCC on
  Windows or a native GCC-compatible compiler on other platforms. Set `--cc`
  or put the compiler on PATH. With an onboard estimate, dashed lines show
  the recording alongside the recomputation. Provide the mounting angles and
  original accelerometer range for raw captures, including 4 g older logs.
- Wheelie metrics are estimates from recorded tilt and speed or come from the
  production detector on a raw replay. The map uses recorded GPS positions
  on an offline grid. Widgets with unavailable data display a gap or dash.
- Use the timeline, arrow keys, or a highlight to seek. Scroll over a chart
  to zoom all tracks, drag to pan, and click to seek. The route has separate
  zoom and pan. Click a route segment to seek to it.
- The MP4 stays in the browser. A positive offset advances the clip relative
  to ride time. Playback requires an MP4 codec the browser can decode.

To package the viewer on Windows, install PyInstaller and run this command
from `firmware_mt07_telmod`.

```powershell
$dashboardAssets = (Resolve-Path tools/replay_dashboard_web).Path
python -m PyInstaller --onefile --name mt07-replay --distpath build-sim --workpath build-sim/replay-dashboard-build --specpath build-sim --add-data "${dashboardAssets}:replay_dashboard_web" tools/replay_dashboard.py
```

The Python entry point launched from the source checkout is the supported
way to recompile the C EKF. The one-file package serves the dashboard and
loads telemetry without the source tree.
