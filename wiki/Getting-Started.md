# Getting started

Start on a bench with USB-C power and the motorcycle harness disconnected. The four ESP-IDF applications are alternative images for the ESP32-S3. [Safety and liability](../README.md#safety-and-liability) · [Hardware reference](Hardware.md)

## Choose the application

| Directory | Use |
| --- | --- |
| `hwtest_mt07_telmod` | Board bring-up, BMI270 streaming and UBX GPS checks. [Hardware test](Hardware-Test.md) |
| `gvret_mt07_telmod` | Classic CAN capture in SavvyCAN over native USB or Wi-Fi TCP. [GVRET bridge](GVRET-Bridge.md) |
| `bletest_mt07_telmod` | Raw IMU/GPS and optional listen-only CAN over BLE. [BLE telemetry](BLE-Telemetry.md) |
| `firmware_mt07_telmod` | Live roll and pitch, mounting tare and BLE. [Telemetry firmware](Telemetry-Firmware.md) |

Keep the sibling projects together. The two BLE builds use sources from the hardware-test directory, and the telemetry build also uses the bletest GATT sources. [System architecture](01-System-Architecture.md#application-boundaries)

## Build and flash

1. Install ESP-IDF 6.1.1 and its ESP32-S3 tools. Open an ESP-IDF terminal. For VS Code, open the repository workspace and select the intended project folder for ESP-IDF actions. [Workspace](../mt07-esp32s3-telmod.code-workspace)
2. From the repository root, build the bench image. On a fresh configuration, choose the target first. The projects use ESP32-S3 defaults for 16 MB flash without PSRAM.

   ```sh
   cd hwtest_mt07_telmod
   idf.py set-target esp32s3
   idf.py build
   idf.py -p COM5 flash monitor
   ```

3. Substitute the native USB serial port assigned to your board for `COM5`. For another image, run the ESP-IDF commands from its project folder. Use `idf.py menuconfig` before building to change GPS UART settings, mounting angles or CAN and GVRET options.
4. Close the serial monitor before opening SavvyCAN or a serial plotter on the same port. Use `idf.py -p COM5 flash` without `monitor` for the native USB GVRET image. Attach the external antenna before starting BLE or Wi-Fi. [Troubleshooting](Troubleshooting.md)

For live lean, complete the [mounting and calibration workflow](03-Hardware-Mounting-and-Calibration.md). For desktop tools, see [Android and Windows](Android-and-Windows.md) and [Simulation and validation](04-Simulation-and-Validation.md).
