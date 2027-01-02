# TRACE Core

The production firmware targets the 2025 Yamaha MT-07 CAN architecture and the TRACE PCB. Vehicle wiring, CAN mappings and mounting must be validated for any adaptation.

This ESP-IDF project runs the four-state roll/pitch EKF and advertises as **TRACE-Core** over BLE. It builds with the shared BMI270, UBX and NimBLE ESP-IDF components under the repository root. [System architecture](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/01-System-Architecture.md) · [Firmware setup](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Telemetry-Firmware.md)

Flash the board, attach the external antenna and keep the motorcycle upright and still through BMI270 initialization, restoration of saved CRT/FOC values and EKF initialization. Press and release **FUNC** to start a mounting tare. The firmware saves roll and pitch to ESP32 NVS and restores them on boot. Configure yaw under **IMU & Sensor Acquisition** in the [TRACE menu](../wiki/Menuconfig.md). [Mounting and calibration](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/03-Hardware-Mounting-and-Calibration.md)

## Velocity source for attitude estimation

The default build uses GNSS speed regression. To try the integrated filter,
enable **Use CAN wheel speeds and GNSS for attitude aiding** in menuconfig
(`CONFIG_MT07_EKF_CAN_VELOCITY_AIDING`) and rebuild. Disable it to return
to regression. The firmware compiles one estimator and runs it in the IMU
task. There is no shadow task, event queue or comparison log.

The optional two-state filter predicts speed and longitudinal acceleration
at each IMU step. Front (`0x765`) and rear (`0x756`) wheel speeds are
decoded in 0.01 km/h units. Each axle supplies its latest new reading once.
Readings older than 25 ms at handoff are discarded. GNSS and wheel arrivals
are applied on the next IMU tick without ECU or receiver delay compensation.
No rear pulse counter is used.

* Rear speed expires after 150 ms. Front and GNSS expire after 300 ms.
  Wheel loss leaves a GNSS-only Kalman filter. GNSS loss allows wheel-only
  aiding with doubled variance. With no fresh speed, the existing gravity
  qualification and gyro prediction apply.
* The filter rejects innovations beyond five standard deviations. If the
  axle difference exceeds the larger of 1 m/s and 5% of incoming wheel speed,
  that wheel's variance increases 16-fold. Unresolved disagreement without
  GNSS suspends dynamic corrections. A detected wheelie suppresses front input.
* Acceleration aiding requires the configured minimum speed and acceleration
  limit, and acceleration variance below 16 (m/s^2)^2. Velocity uncertainty
  increases measurement variance. BLE aiding code 3 denotes dynamic aiding
  in this build and does not guarantee a current GNSS fix.

The CAN option is experimental. Both wheels can share rolling-radius errors.
Paired simulations improved braking but increased hill and slalom pitch error.
See [MATLAB comparison](../trace_tools/trace_matlab/README.md) before enabling it.

## STAT and FUNC

The status task drives the STAT LED (GPIO21) and debounces the FUNC button (GPIO14) on Core 1
below IMU priority (Core 0 on single-core builds).

For troubleshooting, enable **TRACE Core status LED → Log STAT timing after BLE
connection** (`CONFIG_MT07_STAT_BLE_DEBUG`, off by default). Five seconds after
each connection, STAT logs the number of LED on commands, longest polling gap,
FUNC state and diagnostic mask. GPIO errors and FUNC diagnostic logs remain
enabled independently.

**Short press and release** requests a mounting tare. **Hold for 3 seconds**
to read diagnostics without requesting a tare. Keep the motorcycle still
while calibration is active. The default heartbeat repeats every 2 seconds.

| STAT pattern | Meaning |
| --- | --- |
| Solid for 500 ms at boot | LED check |
| Slow blink (1 Hz) | Waiting for the first valid EKF estimate or reinitializing |
| One short pulse | Estimate ready, no BLE client |
| Two short pulses | Estimate ready and BLE connected. Core is waiting for GNSS, a recognized CAN frame or both. |
| Three short pulses | Estimate ready and BLE connected. GNSS and CAN both pass the checks in diagnostics 2–4. |
| Steady during calibration | Mounting tare, gyro CRT or FOC in progress |
| Three quick flashes once | Calibration succeeded |
| Rapid blinking for 3 seconds | Calibration rejected or failed |
| Continuous rapid blinking (5 Hz) | IMU failed or samples stalled |
| Repeating groups of five | BLE startup failed before the sensor tasks started |

A BLE connection does not confirm recording. A valid estimate can be gyro-only.
With no BLE client, use the FUNC button to check GNSS and CAN separately.

Diagnostics show the active codes once in ascending order, with a pause
between groups. A single **long** light means no faults were detected.
Normal indication resumes automatically. Calibration takes priority.

| Flashes | Diagnostic |
| ---: | --- |
| 1 | IMU failed, no initial sample after 5 s, or sample stream stalled for over 250 ms. Blocking CRT/FOC and restart have a 30 s allowance. |
| 2 | No recent NAV-PVT message (700 ms at the default 10 Hz). |
| 3 | NAV-PVT received but position invalid or reported speed error above 0.5 m/s. |
| 4 | No recognized vehicle CAN frame in the last 500 ms. |
| 5 | BLE service initialization failed. |
| 6 | EKF estimate unavailable. |
| 7 | IMU sample gap of at least two periods (10 ms at 200 Hz) within the last 5 seconds. |

Use **TRACE Core status LED** in menuconfig to change the heartbeat interval,
toggle startup and heartbeat, calibration feedback, IMU fault indication or
FUNC button diagnostics. With diagnostics disabled or the STAT LED disconnected, an extended
press and release retains the original tare behavior.

## CAN reception

The firmware defaults to **Acknowledged receive**, which enables TWAI acknowledgments and controller error signaling. Bridge `TX_EN1` to enable the transceiver's transmitter. The firmware decodes incoming vehicle frames and has no application CAN transmit path. Select **Listen-only** under **TRACE Hardware & Firmware Configuration → CAN / TWAI Bus Interface → TWAI operating mode** for passive capture.

## Android companion

Select **TRACE Core** and tap **Connect** in TRACE Connect. The app displays ground speed, roll, pitch, aiding and a GPS trail. Use **Calibrate mounting** to start the same mounting tare as FUNC. Record to `.mlog`, add markers, export the recording or review the saved estimate using the replay timeline. [Android workflow](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Android-and-Windows.md) · [Binary capture format](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md#binary-capture-format)

From this directory, extract the saved device estimate and generate an interactive HTML report with the following command.

```sh
python ../trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py ride.mlog --device-estimate --output board_lean.csv
```

To recompute from raw IMU and GPS, omit `--device-estimate`, use a native C17 compiler and pass the active mounting angles with `--mount ROLL PITCH YAW`. [Replay guide](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md)

## Desktop simulation and replay

The live cockpit, synthetic scenarios, replay CLI, and dashboard live
under [trace_tools/sim_tools](../trace_tools/sim_tools/). The Windows
distributions include the required native engines and runtime DLLs.
The [desktop tools guide](../trace_tools/sim_tools/README.md) covers builds,
portable launch paths, and source commands.

The live cockpit updates the production EKF at 100 Hz and draws the last
15 seconds. The speed slider sets a cruise target. Acceleration or braking
overrides cruise until the command returns to zero. A GPS dropout stops
fixes so the ordinary EKF age limit takes effect.

[Simulation and validation](../wiki/04-Simulation-and-Validation.md) · [EKF equations](lean_ekf.md)

## API reference

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`. [Documentation maintenance](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Documentation.md#doxygen-and-api-documentation)
