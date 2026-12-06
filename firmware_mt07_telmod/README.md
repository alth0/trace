# MT-07 telemetry firmware

This firmware runs the BMI270 and FOXEER M10Q-250 together, estimates
motorcycle roll and pitch, and publishes them over NimBLE. It is an
experimental estimator for logging and controlled testing. Keep vehicle
control and safety systems independent of its output.

## Build and connect

From this project directory in an ESP-IDF 6.1.1 terminal:

```sh
idf.py menuconfig
idf.py build
idf.py -p COM5 flash monitor
```

Replace `COM5` with the board's USB port. The build targets the ESP32-S3
with 16 MB flash and no PSRAM. Use **MT-07 hardware tests** in `menuconfig`
to configure the GPS UART. Its defaults are ESP32 TX GPIO17, RX GPIO18,
and 115200 baud. Attach the board's BLE antenna and keep the motorcycle
still at startup for the initial tilt and gyro bias estimate.

In Android's **nRF Connect for Mobile**, connect to **MT07-LEAN** and enable
notifications on the characteristics you want:

| Characteristic | UUID suffix | Nominal rate |
| --- | --- | ---: |
| Raw IMU | `783b0002` | 60 Hz |
| GPS | `783b0003` | 10 Hz |
| Lean and pitch | `783b0004` | 60 Hz |

The service UUID is `4d740700-92b6-4ceb-91e2-9214783b0001`. The IMU and GPS
packets use the formats in the BLE sensor test guide.
The lean characteristic UUID is `4d740700-92b6-4ceb-91e2-9214783b0004`.
Its 9-byte packet is little-endian.

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | uint32 | IMU device uptime in milliseconds, wrapping at 32 bits |
| 4 | int16 | Roll in hundredths of a degree. Positive means right lean. |
| 6 | int16 | Pitch in hundredths of a degree. Positive means nose up. |
| 8 | uint8 | Aiding status for this estimate |

Aiding status `0` means uninitialized, with zero angles. `1` means
gyro-only propagation, `2` means gravity correction in quiet conditions,
and `3` means correction with GPS-derived acceleration. The BLE connection
and client determine actual notification delivery timing. This prototype
allows unpaired clients to subscribe to telemetry, including GPS position.

## Mounting and sensor fusion

With the default mounting angles, BMI270 **+X points forward, +Y points
right, and +Z points down**. For a different mount, set the three angles in
**MT-07 IMU mounting**. The transform rotates raw sensor vectors about X,
Y, then Z into the motorcycle frame. On the bench, check the sign by
tilting the assembly right, and check the zero reading with the motorcycle
upright on level ground.

The four-state extended Kalman filter estimates roll, pitch, and the two
associated gyro-axis biases. Gyro rates predict attitude at the IMU sample
rate. During motion, the filter differentiates consecutive GPS north/east
velocities, smooths that acceleration, and projects it into forward and
right directions. It uses that acceleration with gravity to predict the
accelerometer reading in the motorcycle frame. This gives the filter a way
to correct roll during a turn, when the raw accelerometer alone measures
both gravity and vehicle acceleration.

The GPS correction uses recent, accurate velocity and assumes that course
over ground approximates the motorcycle's heading. Low speed, GPS loss,
slip, bumps, and pitch near vertical can degrade or suspend the estimate.
Gyro-only estimates can drift. Mount alignment and real-vehicle accuracy
need validation.

NAV-PVT field definitions are from the
[u-blox M10 interface description](https://content.u-blox.com/sites/default/files/documents/u-blox-M10-SPG-5.21_InterfaceDescription_UBXDOC-304424225-20430.pdf#page=103).

## Documentation

See the [lean EKF math](lean_ekf.md) for the model, Jacobians, GPS gating,
and a worked turn example. Run `doxygen Doxyfile` from this project directory
and open `doc/html/index.html` for the API reference. The documentation build uses Python, and the HTML
loads MathJax from a CDN to typeset the equations.

## Simulate the lean EKF

The desktop simulator compiles the same `main/lean_ekf.c` used on the board.
It feeds it synthetic 100 Hz IMU and 10 Hz GPS data for a 36-second
level-road trajectory with a right turn and a left turn. The two runs use
identical sensor noise and gyro drift. One run drops GPS between 10 and
21 seconds by default.

From this directory, with Python and a native GCC-compatible C compiler:

```sh
python -m pip install matplotlib
python tools/simulate_lean_ekf.py
```

Use `--cc` to select a native compiler outside your PATH and
`--outage-start` / `--outage-end` to move the dropout window. The script
writes `lean_ekf.png`, `continuous.csv`, and `dropout.csv` in the
Git-ignored `build-sim/` folder. Each CSV includes the true and estimated
angle, the error, and the EKF aiding status.

The noise and motion are synthetic. The comparison exercises the estimator
and its GPS dropout behavior under a known trajectory.

To run the same EKF against a recording, follow the
[BLE capture and replay instructions](../bletest_mt07_telmod/README.md#capture-data-for-offline-ekf-replay).

Replay writes a self-contained HTML report next to the result CSV and opens
it in a browser when run from an interactive terminal. Inspect the roll and
pitch traces with zoom and hover. The strip below the plot shows the EKF's
aiding mode. To open a report for an existing result CSV, run the following
command from the firmware directory.

```sh
python tools/replay_lean_ekf.py lean_replay.csv --plot-only
```

Use `--no-browser` to save the HTML without opening it, or `--no-plot` for CSV
output only.
