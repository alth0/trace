# Troubleshooting

## Build, flash and editor

| Symptom | Check |
| --- | --- |
| `idf.py` or CMake is unavailable | Open an ESP-IDF 6.1.1 terminal, then change into the directory containing the intended project's `CMakeLists.txt`. [Build and flash](Getting-Started.md#build-and-flash) |
| The serial port is absent or busy | Check the USB-C data cable and the board's assigned port. Close any monitor, serial plotter or SavvyCAN connection using the port. |
| ESP-IDF headers are underlined but the build works | Run `idf.py reconfigure` in the project and check that the C/C++ extension or clangd is using its generated `build/compile_commands.json`. Native `tools/` programs have separate host compile flags. |
| A Cygwin-hosted GCC reports a missing shared library on Windows | Run the Python driver in Cygwin or make that toolchain's runtime directory available on PATH. With the default Cygwin installation, try `$env:Path = 'C:\cygwin64\bin;' + $env:Path` in PowerShell before invoking the driver. Supply `--cc` with the full path to a GCC that builds Windows executables. [Simulation command](04-Simulation-and-Validation.md#run-the-simulator) |

## Hardware and CAN

| Symptom | Check |
| --- | --- |
| STAT blinks quickly while waiting for FUNC in the hardware test | The startup check failed. Read the log for the BMI270 SPI or local TWAI error. [Bench checks](Hardware-Test.md#boot-checks-and-func) |
| GPS shows satellites and no coordinates | The UART is delivering valid UBX packets. Wait for a position fix with a clear sky view. |
| GPS reports no valid NAV-PVT packets | Check module power, TX/RX crossover, baud and the UART1 pin selection in menuconfig. Run the polled hardware test first. [GPS test](Hardware-Test.md#gps-test) |
| SavvyCAN connects but no frames arrive | Verify that CAN traffic is present, match bitrate and check CAN H/L, ground and termination. A passive monitor provides no acknowledgment. For TCP, confirm the board's AP and port 23. [GVRET setup](GVRET-Bridge.md#connect-savvycan) |
| Active bench transmission fails | Confirm the firmware's active mode, the isolated bus and a peer that can ACK. Check `TX_EN1` is bridged for hardware transmission. [CAN jumpers](Hardware.md#can-jumpers) |
| The GVRET AP fails to start | Check that the SSID is 1–32 bytes and the WPA2 passphrase is 8–63 bytes before rebuilding. [Transport settings](GVRET-Bridge.md#configure-and-flash) |

## BLE, calibration and replay

| Symptom | Check |
| --- | --- |
| Android cannot find the board | Check antenna and Bluetooth permissions. Select **TurnScope Core** for TurnScope-Core or **BLE test** for TurnScope-BLE, then tap **Connect**. Disconnect any other client. [Android setup](Android-and-Windows.md) |
| CAN recording is unavailable | Use **BLE test**, build with CAN capture enabled and negotiate an ATT MTU of at least 28. [CAN notification](BLE-Telemetry.md#can-notification) |
| The Windows simulator fails to advertise | Enable Bluetooth and check peripheral role support. Run `TurnScopeLabBleSimulator.exe --self-test` to test packet generation without a radio. [Windows simulator](Android-and-Windows.md#test-with-the-windows-ble-simulator) |
| Screen-off capture stops early | Check the connection, foreground service notification and battery exemption. [Screen-off capture](Android-and-Windows.md#screen-off-capture) |
| Roll and pitch are blank in replay | Aiding code 0 means the filter is waiting to initialize. After sensor streaming starts, record at least one second while still to allow for the 500 ms quiet initialization window. A gap above 100 ms or excessive pitch can require initialization again. [Prediction](02-Sensor-Fusion-and-EKF.md#prediction) |
| Lean sign or level offset looks wrong | Check the installed axes and yaw. Tare upright and level. Supply the same mounting angles to replay with `--mount`. [Calibration](03-Hardware-Mounting-and-Calibration.md) |
| The app reports rejected calibration | Keep the bike still and inspect the serial log for motion, IMU sample gaps or NVS errors. If GPS previously reported motion, wait for a fresh accepted stationary fix. [Calibration checks](03-Hardware-Mounting-and-Calibration.md#perform-and-verify-mounting-tare) |
| `--device-estimate` finds no lean records | Use a `.mt07` capture with an TurnScope-Core estimate stream, or recompute from raw IMU/GPS with the standard replay command. [Replay](Replay-and-Simulation.md#replay-an-android-recording) |
