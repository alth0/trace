# TRACE Wiki

TRACE (Telemetry Recording, Attitude & CAN Evaluation) is designed around the 2025 Yamaha MT-07 electrical and CAN architecture. The ESP32-S3 board acquires BMI270 and u-blox M10 telemetry, estimates attitude and decodes that motorcycle's CAN signals. Other vehicles require wiring, CAN mapping, mounting and estimator validation. The KiCad design and the ESP-IDF, Android and host tools are versioned together. [Repository README](../README.md)

## Engineering guides

1. [System architecture](01-System-Architecture.md) follows the inputs from the two sensors to the live EKF, BLE stream and phone recording.
2. [Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md) explains the four states, acceleration model and gating thresholds.
3. [Hardware mounting and calibration](03-Hardware-Mounting-and-Calibration.md) covers installation, BMI270 CRT, stationary tare and NVS.
4. [Simulation and validation](04-Simulation-and-Validation.md) runs the production estimator against known truth and explains the metrics.

## Workflows and references

| Goal | Page |
| --- | --- |
| Install the toolchain and flash the ESP32-S3 | [Getting started](Getting-Started.md) |
| Configure the board, sensors and application | [Menuconfig](Menuconfig.md) |
| Check connector pins, jumper settings and signal names | [Hardware reference](Hardware.md) |
| Verify the board and plot IMU data on a bench | [Hardware test](Hardware-Test.md) |
| Estimate lean live and connect to TRACE-Core | [Telemetry firmware](Telemetry-Firmware.md) |
| Subscribe to raw data or decode BLE packets | [BLE telemetry](BLE-Telemetry.md) |
| Capture CAN in SavvyCAN | [GVRET bridge](GVRET-Bridge.md) · [GVRET protocol](GVRET-Protocol.md) |
| Use the phone recorder or synthetic BLE peripheral | [Android and Windows](Android-and-Windows.md) |
| Re-run a recorded session through the filter | [Replay and simulation](Replay-and-Simulation.md) |
| Implement a MotoLog binary reader or writer | [.mlog binary format specification](MT07-Binary-Format.md) |
| Diagnose toolchain, hardware or recording problems | [Troubleshooting](Troubleshooting.md) |
| Generate the API docs or export the native Wiki | [Documentation maintenance](Documentation.md) |

[Safety and liability](../README.md#safety-and-liability)
