# MT-07 Telemetry Logger Wiki

The MT-07 Telemetry Logger is an experimental ESP32-S3 board for a 2025
Yamaha MT-07. The repository includes the KiCad design, four ESP-IDF
applications, an Android recorder, and desktop tools for BLE simulation and
offline lean estimation.

## What do you want to do?

| Goal | Start here |
| --- | --- |
| Set up the tools and flash the board | [Getting started](Getting-Started.md) |
| Look up a connector, pin assignment, or parts list | [Hardware](Hardware.md) |
| Check the board on a bench | [Hardware test](Hardware-Test.md) |
| Capture Classic CAN frames in SavvyCAN | [GVRET bridge](GVRET-Bridge.md) |
| Stream raw sensor data over BLE | [BLE telemetry and packet formats](BLE-Telemetry.md) |
| Run the live lean and pitch estimator | [Telemetry firmware](Telemetry-Firmware.md) |
| Record a session on Android or test with the Windows BLE simulator | [Android and Windows](Android-and-Windows.md) |
| Replay a capture, view markers, or compare synthetic EKF runs | [Replay and simulation](Replay-and-Simulation.md) |

## References

- [Architecture](Architecture.md) shows the data flow and shared code.
- [Safety and liability](../README.md#safety-and-liability) applies to all of the hardware and firmware.
- [GVRET protocol](GVRET-Protocol.md) documents the bridge's wire format.
- [Lean EKF math](../firmware_mt07_telmod/lean_ekf.md) covers the equations, covariance, and a worked example.
- [Troubleshooting](Troubleshooting.md) covers common connection, sensor, and replay problems.
- [Documentation maintenance](Documentation.md) covers Doxygen and the GitHub Wiki export.
