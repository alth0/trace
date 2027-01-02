# Replay and simulation

Replay uses recorded measurements to recompute the EKF or extract the estimates that were already produced on the board. The [synthetic simulator](04-Simulation-and-Validation.md) supplies known truth for filter validation.

## Replay an Android recording

Use `.mlog` from **TRACE Core** or **bletest**, telemetry CSV from the **Simulator** or a prior app version, or an Android nRF Connect text log with IMU and GPS replay notifications (`783b0002`, `783b0005`). Record a single device boot and start with a quiet interval. The raw replay tool requires both IMU and GPS replay records, even if some GPS fixes are invalid. SavvyCAN GVRET CSV contains CAN frames and is imported in SavvyCAN. [Android export](Android-and-Windows.md#record-from-the-board) · [Packet reference](BLE-Telemetry.md#wire-fields)

Use the packaged `trace-replay-ekf.exe` on Windows, or recompute from source with CMake, Ninja and a native GCC-compatible C17 compiler. [Desktop tools guide](../trace_tools/sim_tools/) Use your active mounting angles instead of the example zeros. `--mount` takes roll, pitch and yaw in degrees and stays fixed for the replay. Get the angles from the serial messages after tare or boot, or the capture's calibration status. The raw replay command does not apply the recorded calibration automatically.

```sh
python trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py ride.mlog --mount 0 0 0 --output lean_replay.csv
```

Pass `--cc` to select the compiler when running from source. Use the same command with `ride.csv` or the nRF Connect text log as input. The Python wrapper orders records by device uptime across a rollover, puts GPS before IMU when timestamps tie and feeds the native program. The native replay uses the same frame transform, GPS speed-accuracy check and EKF as the firmware. [Python input and report wrapper](../trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py) · [Native replay](../trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.c)

Core samples the gyroscope at ±500 °/s and rescales its counts to ±1000 °/s for BLE. The Android raw IMU display and native replay use ±8 g and ±1000 °/s for those recordings. The wire payload and file format carry raw counts without range fields. When replaying a capture made with different ranges, pass `--accel-range` in g and `--gyro-range` in degrees/s. For example, use `--accel-range 4` for older 4 g captures. [IMU configuration](Menuconfig.md)

To extract the roll and pitch already computed on `TRACE-Core`, select `--device-estimate` on a capture that contains lean records. This path does not require the C compiler.

```sh
python trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py ride.mlog --device-estimate --output board_lean.csv
```

Both commands produce `time_s,roll_deg,pitch_deg,aiding,marked`. Empty angles indicate uninitialized output. When recomputing, a mark on a GPS or position record carries through to the next available IMU row. Captures without markers replay with zero flags. Core runs the live estimator at 200 Hz. Bluetooth carries up to 100 IMU samples per second and can have delivery gaps. [Aiding codes](02-Sensor-Fusion-and-EKF.md#aiding-codes)

### Binary capture format

A MotoLog version 1 file starts with the ASCII bytes `MT07LOG` and byte `01`. Each record has a one-byte tag followed by the corresponding fixed-length little-endian BLE payload. The tag's high bit flags an event marker, and the low seven bits are the characteristic's final byte. Tags are `02` IMU, `03` GPS position, `04` lean, `05` GPS replay, `06` calibration, `08` engine RPM and gear, and `0c` extended vehicle CAN. When available, calibration metadata is written at recording start and when it changes. The readers support these seven record kinds. [Wire layouts](BLE-Telemetry.md#wire-fields) · [Android writer](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/CaptureFile.java)

For an independent parser or writer, see the [.mlog binary format specification](MT07-Binary-Format.md) for all field offsets, types, scaling, validity bits, rollover rules, executable reference code and a test fixture.

### Android CSV fields

The telemetry CSV has `kind`, `timestamp_ms` and `marked` columns, alongside these fields. The units are the same as in the BLE packets.

| Kind | Populated fields |
| --- | --- |
| `imu` | `ax_raw`, `ay_raw`, `az_raw`, `gx_raw`, `gy_raw`, `gz_raw` |
| `position` | `position_valid`, `latitude_e7`, `longitude_e7`, `altitude_mm`, `ground_speed_cm_s`, `fix_type`, `satellites` |
| `gps` | `gps_epoch_ms`, `north_mm_s`, `east_mm_s`, `speed_accuracy_mm_s`, `position_valid` |

## Dashboard and interactive report

Run the packaged `trace-replay.exe` to browse the sample or a recorded ride.
In **Analysis**, select an event or click the route to align the signal traces, artificial horizon and G-G plot. Each route dot marks peak lean during a continuous left or right lean of at least 15°. Red outlines indicate inferred braking.

**Measure** compares two points and shows elapsed time, estimated distance and the change in each selected signal. Replay integrates GNSS ground speed. If the recording has no GNSS speed channel, it uses front wheel speed, then rear wheel speed. It excludes intervals longer than 1.5 s for GNSS or 1 s for wheel speeds.

Personal rides open on a local grid. **Streets** requests tiles for the visible area from OpenStreetMap. The recording and video stay local. The simulated sample opens with street tiles.

**Cockpit** offers Street and MFD2 instruments. In **Video**, a positive offset advances the video relative to telemetry. At ride time 10 s, an offset of +1 s shows video time 11 s. Studio offsets the telemetry instead.

For engine readings, record a new `.mlog` in the updated Android app's
**TRACE Core** context, include `783b0008` and `783b000c` in an nRF Connect log,
or supply `rpm` and `gear` columns in a processed `time_s` CSV. The
dashboard shows gear as unavailable when engine readings expire. Choose
**Inspector → EKF replay → Run production EKF** to recompute raw captures with the included C engine.


The replay tool creates a self-contained HTML report beside the output CSV. It opens the browser when run in an interactive terminal. Hover for samples, drag or scroll to zoom, and Shift-drag to pan. Toggle roll and pitch independently. The lower strip shows aiding. Shaded marker bands identify recorded events.

To plot an existing **replay result** CSV, run this from the repository root.

```sh
python trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py lean_replay.csv --plot-only
```

Use `--plot-output` to override the HTML path, `--no-browser` to save without opening a tab, or `--no-plot` for CSV-only replay.

## Synthetic EKF simulation

Run the [nominal and stress scenarios](04-Simulation-and-Validation.md#run-the-simulator) to compare with known attitude. This is separate from the [Windows BLE simulator](Android-and-Windows.md#test-with-the-windows-ble-simulator), which exercises the phone's connection and recording workflow.


### Virtual brake replay

MotoLog vehicle snapshots carry the inferred brake flag when validity mask bit 11 is set. Older recordings derive the state from the 200 ms wheel-speed deceleration window or gravity-free road-frame acceleration, using the same APS and deceleration hysteresis thresholds. The inferred state is available as the `brake` signal in Studio; DECEL remains a numeric wheel-speed measurement.
