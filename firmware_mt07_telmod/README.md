# MT-07 telemetry firmware

This ESP-IDF project runs the four-state roll/pitch EKF and advertises as **MT07-LEAN** over BLE. It builds with the shared BMI270, UBX and NimBLE ESP-IDF components under the repository root. [System architecture](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/01-System-Architecture.md) · [Firmware setup](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Telemetry-Firmware.md)

Flash the board, attach the external antenna and keep the motorcycle upright and still through BMI270 retrim and EKF initialization. Press and release **FUNC** to start a mounting tare. The firmware saves roll and pitch to ESP32 NVS and restores them on boot. Configure yaw under **IMU & Sensor Acquisition** in the [MT07 menu](../wiki/Menuconfig.md). [Mounting and calibration](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/03-Hardware-Mounting-and-Calibration.md)

## CAN reception

The firmware defaults to **Acknowledged receive**, which enables TWAI acknowledgments and controller error signaling. Bridge `TX_EN1` to enable the transceiver's transmitter. The firmware decodes incoming vehicle frames and has no application CAN transmit path. Select **Listen-only** under **MT07 Telemetry Hardware & Firmware Configuration → CAN / TWAI Bus Interface → TWAI operating mode** for passive capture.

## Android companion

Select **Telemetry module** and tap **Connect** in MT07 Telemetry. The app displays ground speed, roll, pitch, aiding and a GPS trail. Use **Calibrate mounting** to start the same mounting tare as FUNC. Record to `.mt07`, add markers, export the recording or review the saved estimate using the replay timeline. [Android workflow](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Android-and-Windows.md) · [Binary capture format](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md#binary-capture-format)

From this directory, extract the saved device estimate and generate an interactive HTML report with the following command.

```sh
python ../tools_mt07_telmod/sim_tools/replay_lean_ekf/replay_lean_ekf.py ride.mt07 --device-estimate --output board_lean.csv
```

To recompute from raw IMU and GPS, omit `--device-estimate`, use a native C17 compiler and pass the active mounting angles with `--mount ROLL PITCH YAW`. [Replay guide](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md)

## Desktop simulation and replay

The live cockpit, synthetic scenarios, replay CLI, and dashboard live
under [tools_mt07_telmod/sim_tools](../tools_mt07_telmod/sim_tools/). The Windows
distributions include the required native engines and runtime DLLs.
The [desktop tools guide](../tools_mt07_telmod/sim_tools/README.md) covers builds,
portable launch paths, and source commands.

The live cockpit updates the production EKF at 100 Hz and draws the last
15 seconds. The speed slider sets a cruise target. Acceleration or braking
overrides cruise until the command returns to zero. A GPS dropout stops
fixes so the ordinary EKF age limit takes effect.

[Simulation and validation](../wiki/04-Simulation-and-Validation.md) · [EKF equations](lean_ekf.md)

## API reference

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`. [Documentation maintenance](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Documentation.md#doxygen-and-api-documentation)
