# Replay and simulation

Use **replay** to run the production EKF on a captured sensor stream.
Use **synthetic simulation** to compare the estimate with a known angle
and to test behavior under controlled noise and GPS dropout.

## Replay an Android recording

Record and export from the [Android app](Android-and-Windows.md#record-from-the-board)
or export an Android nRF Connect text log with the IMU and GPS replay
characteristics. Use a single device boot per capture. Include a stationary
period near the beginning and keep the IMU mounting angles from the setup.

Replay the capture from the repository root using Python and a native
GCC-compatible compiler.

```sh
python firmware_mt07_telmod/tools/replay_lean_ekf.py ride.csv --output lean_replay.csv
```

Pass `--cc` to select a native compiler outside your PATH. Use
`--mount ROLL PITCH YAW` to match the firmware's IMU mounting angles in
degrees. Use the same command with a text log in place of `ride.csv`.

The tool orders the samples by board uptime, handles 32-bit uptime
rollover, and feeds GPS first when timestamps tie. It writes one row per
IMU update with these columns.

| Column | Meaning |
| --- | --- |
| `time_s` | Elapsed time in seconds |
| `roll_deg`, `pitch_deg` | Estimated angles in degrees. Blank during initialization. |
| `aiding` | [EKF aiding code](Telemetry-Firmware.md#aiding-and-limitations) |
| `marked` | `1` for a marked sample and `0` otherwise |

An event marker arriving on a GPS row is carried through to the next
available IMU row. Older captures without `marked` replay with zero flags.
The replay uses the notifications that reached the phone. The 60 Hz BLE
IMU stream and any delivery gaps can make the result differ from the
live firmware's 100 Hz IMU input.

### Android CSV fields

All rows carry `kind`, `timestamp_ms`, and `marked`. Other columns use the
raw units in the [BLE packet reference](BLE-Telemetry.md#wire-fields).

| Kind | Populated fields |
| --- | --- |
| `imu` | `ax_raw`, `ay_raw`, `az_raw`, `gx_raw`, `gy_raw`, `gz_raw` |
| `position` | `position_valid`, `latitude_e7`, `longitude_e7`, `altitude_mm`, `ground_speed_cm_s`, `fix_type`, `satellites` |
| `gps` | `gps_epoch_ms`, `north_mm_s`, `east_mm_s`, `speed_accuracy_mm_s`, `position_valid` |

The `imu` and `gps` rows drive the filter. The `position` rows give a route
record and can also carry event markers.

## Interactive report

Replay writes a self-contained HTML file beside the CSV and opens it from
an interactive terminal. Drag or scroll to zoom, Shift-drag to pan, and
hover for values. Toggle roll and pitch separately. The lower strip shows
aiding mode. Pink bands mark events, and hovering over a marked sample
shows its marker number.

Plot an existing result CSV from the repository root with this command.

```sh
python firmware_mt07_telmod/tools/replay_lean_ekf.py lean_replay.csv --plot-only
```

Use `--plot-output` to set the HTML path, `--no-browser` to save it without
opening a tab, and `--no-plot` for CSV-only replay.

## Synthetic EKF simulation

From `firmware_mt07_telmod`, run the existing model with Python, Matplotlib,
and a native GCC-compatible compiler.

```sh
python -m pip install matplotlib
python tools/simulate_lean_ekf.py
```

The simulator feeds the production EKF synthetic 100 Hz IMU and 10 Hz GPS
data from a 36-second level-road ride. Both runs share the same noise and
gyro drift. One run drops GPS from 10 to 21 seconds by default. Change
the window with `--outage-start` and `--outage-end`.

The ignored `build-sim/` directory receives `lean_ekf.png`,
`continuous.csv`, and `dropout.csv`. The two CSVs contain true roll,
estimated roll, error, and aiding state. Use the comparison to quantify
synthetic tracking and recovery. Use a recording to evaluate real data.
