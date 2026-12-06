# MT-07 Telemetry Logger

Experimental ESP32-S3 telemetry hardware for a 2025 Yamaha MT-07, with
firmware for bench diagnostics, Classic CAN capture, raw BLE logging, and
GPS-aided lean estimation.

**[Open the GitHub Wiki](https://github.com/alth0/mt07-esp32s3-telmod/wiki)** for setup, hardware pinouts,
protocols, Android recording, replay, and troubleshooting. The
[wiki source](wiki/Home.md) is browsable in this checkout.

<p align="center">
  <img width="358" height="441" alt="MT-07 telemetry logger PCB" src="https://github.com/user-attachments/assets/61b7dc77-39fa-42b0-841a-6dbf153399a4" />
</p>

## Projects

| Project | Purpose |
| --- | --- |
| [Hardware test](hwtest_mt07_telmod/) | Boot checks, live BMI270 CSV, and a UBX GPS test |
| [GVRET bridge](gvret_mt07_telmod/) | SavvyCAN capture over USB serial or Wi-Fi TCP |
| [BLE sensor test](bletest_mt07_telmod/) | Raw IMU and GPS telemetry for recording and replay |
| [Telemetry firmware](firmware_mt07_telmod/) | Live EKF roll and pitch estimates |
| [Android recorder](android_mt07_telmod/) | Live BLE display, CSV export, and event markers |
| [Windows BLE simulator](android_mt07_telmod/windows-simulator/) | Synthetic BLE telemetry without the board |
| [KiCad hardware](kicad_mt07_telmod/) | Schematics, PCB layout, and parts lists |

Open the [VS Code workspace](mt07-esp32s3-telmod.code-workspace) to browse
the firmware, hardware, and Android projects together.

## Safety and liability

This is an experimental hardware and firmware project for development and
testing. Do not rely on it for any safety-critical motorcycle function.
Test the hardware and wiring on a bench before connecting it to a motorcycle.
Use active CAN mode only on an isolated bench bus.

Anyone who builds, installs, or uses this project does so at their own risk
and is responsible for safe installation and operation, vehicle compatibility,
and compliance with applicable laws.

To the extent permitted by applicable law, the hardware designs, firmware,
and documentation are provided as is, without express or implied warranties.
The author and contributors disclaim liability for claims, losses, or damages
arising from building, installing, modifying, or using the project. Any
liability that applicable law makes mandatory still applies.
