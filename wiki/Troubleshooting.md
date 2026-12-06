# Troubleshooting

## Build, flash, and editor

| What you see | Check |
| --- | --- |
| `idf.py` or CMake is missing | Open an ESP-IDF 6.1.1 terminal or use the ESP-IDF extension's project commands. Select the intended workspace folder before running a build. |
| No serial port or the port is busy | Use a USB-C data cable, check the selected port, and close ESP-IDF Monitor, SavvyCAN, or the IMU plotter before opening it elsewhere. |
| ESP-IDF headers have editor errors but the build works | Run `idf.py reconfigure` for that project. Its generated `build/compile_commands.json` supplies the firmware include paths and definitions. Host tools under `tools/` are separate native programs and need their own compile flags in the editor. |

## Hardware and CAN

| What you see | Check |
| --- | --- |
| STAT blinks quickly while waiting for FUNC | Read the boot log to identify the failed BMI270 or TWAI test. Check power and the [board pin assignments](Hardware.md#firmware-pin-assignments). |
| GPS reports satellites and no coordinates | The receiver is communicating. Give it a clear sky view and time to get a position fix. |
| GPS times out | Check module power, TX/RX crossover, baud rate, and the UART1 pin selection in `menuconfig`. Use the one-second [GPS test](Hardware-Test.md#gps-test) first. |
| SavvyCAN connects but capture is empty | Match the bus bitrate, make sure traffic is present, and verify wiring and termination. Listen-only mode provides no CAN acknowledgment. For Wi-Fi, confirm the phone or computer is connected to the bridge AP and SavvyCAN uses GVRET TCP port 23. |
| The GVRET AP fails to start | Attach the antenna and check that the configured WPA2 passphrase is 8–63 bytes before rebuilding and flashing. |

## BLE and replay

| What you see | Check |
| --- | --- |
| Android cannot find the board | Check the antenna, Bluetooth permission, and the current firmware. Use **Connect to bletest** for MT07-BLE and nRF Connect for MT07-LEAN. Disconnect other clients before connecting. |
| The Windows simulator fails to advertise | Turn on Bluetooth and check adapter peripheral-mode support. Run `Mt07BleSimulator.exe --self-test` to check packet generation independently of the radio. |
| The app connects but recording is unavailable | Flash the BLE test build with GPS replay characteristic `783b0005` and reconnect. Use app version 1.3 or later for event markers. |
| Screen-off capture stops early | Check the app's Android battery exemption, the Bluetooth link, and the foreground notification. Review the saved CSV for timestamp gaps and check that the phone is still connected. |
| Replay says IMU or GPS data is missing | Export a capture with both `imu` and `gps` rows, or an nRF log with `783b0002` and `783b0005` notifications. Replay a single boot. |
| Roll and pitch are blank | Aiding code 0 means the filter is waiting for a quiet initialization period. Record at least one second while still before starting motion. A long IMU gap or excessive pitch can require initialization again. |
| Lean sign or zero looks wrong | Check the [mounting convention](Telemetry-Firmware.md#set-up-the-board) and pass the same offsets via `--mount` on desktop replay. |

For field names and command examples, see [Replay and simulation](Replay-and-Simulation.md).
