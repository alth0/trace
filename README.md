# TurnScope

TurnScope is an ESP32-S3 motorcycle telemetry system initially developed for the 2025 Yamaha MT-07 with a Bosch BMI270 IMU and a FOXEER M10Q-250 receiver based on u-blox M10. The telemetry firmware estimates roll and pitch with a four-state EKF and streams the estimate and raw sensor data to Android and Windows companion apps over BLE.

## Hardware and wiring

The PCB uses an ESP32-S3-WROOM-1U with an external antenna connector. The five ESP-IDF projects are configured for 16 MB flash and no PSRAM. The board powers the IMU from a dedicated 3.3 V rail and uses an SN65HVD230 for Classic CAN. [KiCad schematic](turnscope_hardware/turnscope-core.kicad_sch) · [PCB layout](turnscope_hardware/turnscope-core.kicad_pcb)

The table lists the stock wiring. GPIO numbers and UART directions are relative to the ESP32-S3. Connector numbers refer to the PCB connectors.

| Interface | ESP32-S3 pins or connector | Signal or wiring |
| --- | --- | --- |
| USB-C | J1, GPIO19 / GPIO20 | Native USB Serial/JTAG, D− / D+. Use a data cable for flashing. |
| BMI270 SPI2 | GPIO10 / 11 / 12 / 13 | CS / MOSI / SCK / MISO. The onboard IMU runs at 100 Hz with ±8 g accelerometer and ±1000 °/s gyro ranges. |
| GPS UART1 | GPIO17 TX / GPIO18 RX | GPS1 pin 3 → receiver RX, receiver TX → GPS1 pin 2. GPS1 pin 1 is GND and pin 4 is the board's `VCC_5V` rail. |
| CAN controller | GPIO4 TX / GPIO5 RX | On-board connection to SN65HVD230. Connect the bus at J2. |
| CAN and vehicle power | J2 pins 1 / 2 / 3 / 4 | `MT_12V` / GND / CAN H (`CAN_P`) / CAN L (`CAN_N`). This is the PCB pinout. Verify the vehicle-side harness separately. |
| Controls | GPIO14 / GPIO21 | FUNC input, active low / STAT output, active high. BOOT pulls GPIO0 low and RESET pulls `CHIP_PU` low. |

The telemetry firmware probes 230400 baud first and moves receivers found at a fallback rate to 230400. The hardware test and bletest use the configured baud rate (default 115200). Select the swapped TX/RX setting in `idf.py menuconfig` if the wiring requires it. The telemetry firmware defaults to acknowledged receive; bridge `TX_EN1` for physical acknowledgments. For passive CAN capture, select Listen-only and leave `TX_EN1` open. Use `TERM1` pins 1–2 only when the board is meant to provide a 120 Ω end termination. [Hardware and connector reference](wiki/Hardware.md)

## Quick start

Install ESP-IDF 6.1.1 with the ESP32-S3 tools and open an ESP-IDF terminal. For a first bench check, use USB-C power and leave the vehicle harness disconnected. From the repository root, substitute the board's serial port for `COM5`.

```sh
cd turnscope_hwtest
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

Press FUNC to start the IMU stream. Release and press it again to switch to the UBX GPS check. For live lean and pitch, repeat the build and flash steps in `turnscope_core`, attach the external antenna, and select **TurnScope Core** in the Android app. Set the GPS pin order and mounting yaw under `idf.py menuconfig` before building if your setup differs from the defaults. [Build and flash](wiki/Getting-Started.md) · [Mount and calibrate](wiki/03-Hardware-Mounting-and-Calibration.md)

Run these commands from the repository root in a Python environment with a GCC-compatible C17 compiler, CMake and Ninja on PATH. The script builds the production EKF for the host and runs the nominal and stress scenarios.

```sh
python -m pip install matplotlib
python turnscope_tools/sim_tools/simulate_lean_ekf/simulate_lean_ekf.py
```

Open `simulation-results/lean_ekf.png` and `lean_ekf_stress.png` in the same directory. Use `--cc` to select a native compiler by path. [Simulation and validation](wiki/04-Simulation-and-Validation.md)

## Projects

| Project | Use |
| --- | --- |
| [TurnScope Core](turnscope_core/) | Live EKF attitude, mounting tare and BLE telemetry |
| [Hardware test](turnscope_hwtest/) | BMI270 SPI and TWAI boot checks, IMU CSV and UBX GPS bring-up |
| [BLE sensor test](turnscope_bletest/) | Raw IMU and GPS streams for replay, with optional listen-only CAN recording |
| [GVRET bridge](turnscope_gvret/) | Classic CAN capture in SavvyCAN over native USB or Wi-Fi TCP |
| [TurnScope Lab (CAN HiL)](turnscope_tools/turnscope_lab_hil/) | Second ESP32-S3 board generates the nine MT-07 CAN IDs on an isolated bench, controlled by a Windows USB serial companion |
| [TurnScope Connect for Android](turnscope_tools/turnscope_connect_android/) | Live gauges and GPS trail, mounting calibration, `.mt07` recording and timeline replay |
| [TurnScope Connect for Windows](turnscope_tools/turnscope_connect_windows/) | Native BLE central, live cockpit, calibration, compatible recordings and timeline replay |
| [Windows BLE simulator](turnscope_tools/sim_tools/ble_simulator/) | Synthetic BLE sensor notifications for app development |
| [TurnScope Lab, Replay and Studio](turnscope_tools/sim_tools/) | Live EKF cockpit, synthetic scenarios, and recording replay |
| [KiCad design](turnscope_hardware/) | Schematics, PCB layout, component libraries and parts lists |

Open the multi-root workspace to browse the projects together. All standalone applications, simulation, replay and diagnostic tools are collected in [`turnscope_tools`](turnscope_tools/). [VS Code workspace](turnscope.code-workspace)

## Compatibility

TurnScope preserves existing .mt07 recordings, the MT07LOG binary signature, BLE UUIDs, Android application ID, NVS keys and CONFIG_MT07_* symbols. Connect discovers TurnScope-Core and TurnScope-BLE as well as legacy StreetScope-Core, StreetScope-BLE, MT07-LEAN and MT07-BLE devices. The repository URL is unchanged.

## Shared firmware components

The five ESP-IDF projects resolve shared modules under [`components/`](components/).
Each app's `main/` declares its dependencies by component name. Configure board and application settings through the [shared TurnScope menu](wiki/Menuconfig.md).

| Component | Used by |
| --- | --- |
| [`bmi270_imu`](components/bmi270_imu/) and [`gps_ubx`](components/gps_ubx/) | Telemetry firmware, bletest, hwtest |
| [`ble_telemetry`](components/ble_telemetry/) | Telemetry firmware, bletest |
| [`can_twai`](components/can_twai/) | Telemetry firmware, hwtest, GVRET, bletest CAN capture, and CAN HiL simulator |
| [`turnscope_config`](components/turnscope_config/) | Shared menu for all five ESP-IDF projects and FUNC/STAT setup |

## Wiki

Start with the four engineering guides. These links open the versioned Wiki source in this checkout. [GitHub Wiki](https://github.com/alth0/mt07-esp32s3-telmod/wiki)

1. [System architecture](wiki/01-System-Architecture.md)
2. [Sensor fusion and EKF](wiki/02-Sensor-Fusion-and-EKF.md)
3. [Hardware mounting and calibration](wiki/03-Hardware-Mounting-and-Calibration.md)
4. [Simulation and validation](wiki/04-Simulation-and-Validation.md)

| Task | Wiki pages |
| --- | --- |
| Start or browse | [Home](wiki/Home.md) · [Getting started](wiki/Getting-Started.md) · [Menuconfig](wiki/Menuconfig.md) |
| Wire or bring up the board | [Hardware reference](wiki/Hardware.md) · [Hardware test](wiki/Hardware-Test.md) |
| Capture CAN | [GVRET bridge](wiki/GVRET-Bridge.md) · [GVRET protocol](wiki/GVRET-Protocol.md) |
| Stream or record | [BLE packet reference](wiki/BLE-Telemetry.md) · [Android and Windows](wiki/Android-and-Windows.md) |
| Reprocess recordings | [Replay and simulation](wiki/Replay-and-Simulation.md) · [.mt07 binary format specification](wiki/MT07-Binary-Format.md) |
| Maintain or diagnose | [Troubleshooting](wiki/Troubleshooting.md) · [Documentation and Doxygen](wiki/Documentation.md) |

Previous entry points remain available for existing links. [Architecture](wiki/Architecture.md) · [Telemetry firmware guide](wiki/Telemetry-Firmware.md)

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
