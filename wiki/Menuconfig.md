# ESP-IDF menu configuration

Run these commands from any of the five ESP-IDF project directories, including [the HiL project](../turnscope_tools/turnscope_lab_hil/). On a
fresh checkout, select the target with `idf.py set-target esp32s3` first.

```sh
idf.py menuconfig
idf.py reconfigure
idf.py build
```

In **TurnScope Hardware & Firmware Configuration**, each app shows the
entries for its own hardware and services. The menu definitions live in
[`components/turnscope_config`](../components/turnscope_config).

| Menu | Projects and stock settings |
| --- | --- |
| **Board & Pinout Mapping** | IMU on SPI2 (MOSI 11, SCK 12, MISO 13, CS 10) and GNSS on UART1 (host TX 17, RX 18) on the three sensor apps. CAN TX 4 and RX 5 on hwtest, bletest and GVRET. FUNC 14 active-low and STAT 21 active-high on firmware and hwtest. |
| **IMU & Sensor Acquisition** | Sensor apps share 100 Hz, ±8 g, ±1000 degrees/s, normal accelerometer filtering and gyro OSR4. Firmware also shows FRD mounting angles, mounting tare and EKF startup thresholds. |
| **GNSS / GPS Receiver** | Firmware requests the Automotive M10 profile at 230400 baud with 10 Hz NAV-PVT and NAV-SAT every fifth navigation solution. Bletest streams NAV-PVT at the configured baud, 115200 by default. Hwtest polls NAV-PVT once per second at the configured baud, also 115200 by default. |
| **Lean & Attitude EKF + Wheelie Detection** | Firmware exposes covariance, GPS recovery, gravity fallback, accelerometer and wheelie thresholds. Convert the integer tuning values using the scale in each entry's help. |
| **CAN / TWAI Bus Interface** | 500 kbit/s stock bitrate. Telemetry firmware defaults to Acknowledged receive (bridge `TX_EN1`), with Listen-only available. GVRET and bletest default to Listen-only. Hwtest has an explicit bench self-test, enabled by default, using standard ID `0x123`. Raw capture forwards frame IDs without a motorcycle-specific signal map. |
| **Storage & Telemetry Logging** | Firmware stores mounting tare under the `lean_mount` NVS namespace. The Android app writes ride recordings and CAN exports. |
| **BLE & Wireless Telemetry** | Firmware and bletest default to named Street advertising and a 60 Hz notification scheduler. Stealth omits the name from advertising and still exposes the same service UUID. GVRET selects native USB or Wi-Fi TCP here. |
| **Diagnostics & Debug Logging** | Enable periodic per-module reporting as needed. The default interval is 5000 ms, with periodic reports off. |

## Board and tuning details

- Custom GPIO entries take `-1` for a disconnected signal. An IMU, GPS, or
  CAN bus with a required pin set to `-1` is unavailable. The hwtest starts
  its first available sensor test automatically when FUNC is disconnected.
- Keep the ESP-IDF console on a separate controller from GNSS. The chip's
  native USB pads and the board reset circuit have fixed routing. The stock
  board has a STAT LED. These apps have no shift-light driver, ambient-light
  input, SD/SDMMC logger, or runtime I2C/RMT peripheral use.
- Higher BMI270 ODR choices depend on **FreeRTOS tick rate**. The acquisition
  task polls the two data-ready flags. Actual delivery depends on scheduling
  and the consumer. BLE notification cadence is configured separately.
- The full-scale settings control the firmware's raw input conversion. The
  BLE payload retains its integer counts and does not carry the full-scale
  settings. Record the ranges with captures. Desktop tools use the stock
  firmware profile. The native replay CLI accepts `--accel-range` and
  `--gyro-range` to match a recording. The Android raw IMU display assumes
  the stock ranges.
- With Wi-Fi GVRET, configure an 8–63 byte WPA2 passphrase before building.
  Keep **Listen-only** for passive capture. Normal mode can acknowledge CAN
  traffic and lets GVRET submit frames to bus 0.
- If changing GNSS update rate, keep the dropout timeout above a navigation
  epoch and leave enough UART bandwidth for all selected messages. NAV-SAT
  divisor 0 suppresses satellite-status output.

## Migrating a saved configuration

Project `main/sdkconfig.rename` files carry forward GPS UART baud and pin
presets, firmware mount angles, BLE CAN capture, and GVRET transport, Wi-Fi
and CAN mode settings. A previously selected custom CAN bitrate needs to
be selected again as a 125, 250, 500 or 1000 kbit/s preset. Existing NVS
mounting tare stays under its existing namespace unless you change it.

[Hardware](Hardware.md) · [Hardware test](Hardware-Test.md) ·
[Telemetry firmware](Telemetry-Firmware.md) · [BLE telemetry](BLE-Telemetry.md) ·
[GVRET bridge](GVRET-Bridge.md)
