# Getting started

Read [Safety and liability](../README.md#safety-and-liability) before
connecting the board to a motorcycle. Start on a bench with USB-C power and
the CAN bus disconnected.

## Choose the application

Each ESP-IDF application is a standalone project. Flashing an application
replaces the one currently on the ESP32-S3.

| Directory | Use |
| --- | --- |
| `hwtest_mt07_telmod` | First bring-up, BMI270 streaming, and GPS UART checks |
| `gvret_mt07_telmod` | Classic CAN capture in SavvyCAN over native USB or Wi-Fi TCP |
| `bletest_mt07_telmod` | Raw IMU and GPS over BLE for nRF Connect or the Android recorder |
| `firmware_mt07_telmod` | Live GPS-aided lean and pitch estimation over BLE |

The Android recorder and Windows BLE simulator are host applications. The
[Android and Windows guide](Android-and-Windows.md) explains how to use
them with or without the board.

## Build and flash

Install **ESP-IDF 6.1.1** and open an ESP-IDF terminal. For VS Code, open the
[repository workspace](../mt07-esp32s3-telmod.code-workspace) and select the
ESP-IDF project you want to work on. The four firmware projects target
`esp32s3` and default to 16 MB flash. The module has no PSRAM.

For the first bench test, run these commands from the repository root.
Use the native USB serial port assigned to your board in place of `COM5`.

```sh
cd hwtest_mt07_telmod
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

For another firmware project, change into its directory and follow its
wiki guide. Use `idf.py menuconfig` in that directory for settings such as
GPS UART assignment, GVRET transport and bitrate, or IMU mounting angles.

Attach the external antenna before running BLE or Wi-Fi. Close the serial
monitor before handing the port to another program. For the USB GVRET
bridge, open the port in SavvyCAN after flashing.

Continue with the [hardware test](Hardware-Test.md) for the boot checks and
FUNC button sequence. See [troubleshooting](Troubleshooting.md) if the USB
port or toolchain is missing.
