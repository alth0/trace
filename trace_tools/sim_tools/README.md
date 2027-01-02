# TRACE desktop tools

The Windows builds target x64. Copy a tool's entire `dist/` directory and run
its executable. The chart and playback tools use the Windows default browser
when opening a dashboard or HTML report. BLE advertising needs a Windows BLE
adapter with peripheral role support.

| Tool | Executable within its dist folder | Use |
| --- | --- | --- |
| [TRACE Lab - Live EKF](live_ekf/) | `trace-live-ekf.exe` | Run the firmware filter against an interactive ride model at 100 Hz. |
| [EKF scenario simulator](simulate_lean_ekf/) | `trace-simulate.exe` | Run nominal, dropout, stress, and wheelie scenarios. Writes CSVs and PNGs to `simulation-results/` in the working directory. Use `--output-dir` to select another destination. |
| [EKF replay and report](replay_lean_ekf/) | `trace-replay-ekf.exe` | Double-click to replay the bundled sample. Pass a capture path or drop a capture on the executable to replay it. |
| [TRACE Replay](replay_dashboard/) | `trace-replay.exe` | Browse the sample or open an MT07, telemetry CSV, or nRF Connect capture. **Run production EKF** uses the C engine beside the executable. Personal captures and video stay local. Enabling Streets requests visible tiles from OpenStreetMap. |
| [TRACE Studio](overlay_builder/) | `trace-studio.exe` | Place and customize MT07 widgets on onboard video, synchronize telemetry and export MP4 or transparent QuickTime PNG (MOV). |
| [Windows BLE simulator](ble_simulator/) | `TRACELabBleSimulator.exe` | Provide synthetic sensor notifications to the Android app. Run with `--self-test` to check packet output without Bluetooth. |

## Build the Windows distributions

Install x64 Python, MinGW-w64 GCC, CMake, Ninja, and the .NET 10 SDK. From the
repository root, install the packaging requirements and build.

```powershell
python -m pip install -r trace_tools/sim_tools/requirements-build.txt
python trace_tools/sim_tools/build_windows.py
```

Use `--cc` and `--dotnet` for tool paths outside PATH, and set `CMAKE` or
`NINJA` if needed. To build just the replay packages, pass
`--only replay_dashboard replay_lean_ekf`. Building the other packages
without `ble_simulator` does not require the .NET SDK.

The packager builds the native engines, bundles Python and Matplotlib where
used, and publishes the BLE simulator with the .NET runtime. It audits
regular and delay-loaded PE imports and resolves dependencies recursively.
The build replaces the generated `dist/` directories and writes
`runtime-imports.txt` in each. Use `--dll-dir` to
specify a trusted DLL search directory when the build toolchain keeps its
redistributable runtimes in a separate location.

## Build from source

From the repository root, configure the [host CMake project](host/CMakeLists.txt)
with a desktop compiler and Ninja. ESP-IDF component discovery does not
enter this CMake project.

```sh
cmake -S trace_tools/sim_tools/host -B host-build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build host-build
```

The native project links the actual firmware EKF and mounting calibration
sources. The Windows BLE payload DLL links the firmware's IMU and GPS
encoders. The host `sdkconfig.h` contains the stock firmware's Kconfig
defaults that these sources use. After changing those defaults, regenerate
the header and rebuild the packages.

```sh
python trace_tools/sim_tools/host/generate_sdkconfig.py
```

The simulation and replay Python launchers also run from source. Use
`--cc` to select a native compiler. The Android raw IMU display assumes
recording scales of ±8 g and ±1000 °/s. Core samples at ±500 °/s and rescales the gyro for BLE. The command-line replay accepts `--accel-range` in g and
`--gyro-range` in degrees/s for a differently configured recording.

[EKF simulation](../../wiki/04-Simulation-and-Validation.md) ·
[Recording replay](../../wiki/Replay-and-Simulation.md) ·
[Android and Windows BLE](../../wiki/Android-and-Windows.md)

## TRACE Replay

Open **Analysis** to review the route, attitude and G-G plot at one instant.
Choose an event to zoom around it. Click a trace or route segment to seek,
scroll to zoom and drag to pan. **Full ride** resets the chart window.
Select **Measure** and drag between two points for signal changes, elapsed
time and estimated distance. Distance integrates GNSS speed, or wheel speed
if the recording has no GNSS speed. Missing intervals contribute no distance.

**Cockpit** offers Street and MFD2 instruments. Street prioritizes the front
wheel, then rear wheel, then GNSS speed. **Video** aligns a local MP4 using
video time = ride time + offset. **Inspector** contains CAN details and EKF
replay. Dashed angle traces show the recorded estimate after a rerun.

The simulated sample opens with street tiles. Imported rides start on a
local grid. **Streets** sends the visible map area to OpenStreetMap.
Red route outlines indicate inferred braking. Dots mark peak lean within
each continuous left or right lean of at least 15 degrees.
