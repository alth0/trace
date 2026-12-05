# MT-07 Telemetry Logger

A custom ESP32-S3 board for a 2025 Yamaha MT-07. The repository contains the
KiCad design and four ESP-IDF applications for the same board. Use the
hardware-test firmware to check the hardware and plot motion live, or flash the
GVRET bridge to capture Classic CAN traffic in SavvyCAN.

<p align="center">
  <img width="358" height="441" alt="MT-07 telemetry logger PCB" src="https://github.com/user-attachments/assets/61b7dc77-39fa-42b0-841a-6dbf153399a4" />
</p>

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

## Projects

| Project | What it contains |
| --- | --- |
| [Telemetry firmware](firmware_mt07_telmod/README.md) | GPS-aided EKF for motorcycle lean and pitch with raw IMU and GPS over BLE |
| [Hardware-test firmware](hwtest_mt07_telmod/) | Boot-time hardware checks, BMI270 streaming, a UBX GPS test, and a Python serial plotter |
| [GVRET bridge](gvret_mt07_telmod/README.md) | Classic CAN capture over USB serial or Wi-Fi TCP for SavvyCAN |
| [BLE sensor test](bletest_mt07_telmod/README.md) | Concurrent IMU and GPS notifications for Android nRF Connect |
| [KiCad hardware](kicad_mt07_telmod/) | [Project file](kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pro), schematics, [PCB layout](kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pcb), and production files |

To open all firmware projects and the hardware folder in VS Code, use the
[repository workspace](mt07-esp32s3-telmod.code-workspace).

## Hardware

| Subsystem | Components and connections |
| --- | --- |
| Microcontroller | ESP32-S3-WROOM-1U-N16 with 16 MB flash, no PSRAM, and a U.FL connector for an external antenna |
| IMU | Bosch BMI270 over SPI, powered by a dedicated low-noise TPS7A2033 3.3 V LDO |
| CAN | SN65HVD230 transceiver with ESD protection and switchable 120 Ω termination |
| GPS | Foxeer M10Q-250 on a 4-pin JST-XH header with 5 V power and 3.3 V UART |
| Power | 12 V motorcycle input via Molex Micro-Fit 3.0, with polyfuse, TVS protection, and a TPS54302 buck converter. Diode-ORing allows both USB-C and bike power to be connected. |
| Expansion | 5-pin JST-XH header exposing `GND`, `IO6`, `IO7`, `5V`, and `3V3` |
| Controls and USB | Native USB-C for flashing and the debug console, STAT LED, and BOOT, RESET, and FUNC buttons |

## Quick start

Use an **ESP-IDF 6.1.1** terminal and connect the board over USB-C. The
commands below start from the repository root. Replace `COM5` with the board's
serial port. Flashing a firmware project replaces the application currently on the board.

### Stream motion data

```sh
cd hwtest_mt07_telmod
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

At boot, the firmware checks the BMI270 chip ID and queues a 500 kbps CAN
self-test frame. While waiting for **FUNC**, **STAT** blinks slowly if both
checks pass and quickly if either reports an error. Press **FUNC** to start
timestamped accelerometer and gyroscope CSV output. Both sensors are
configured for 100 Hz.

Release and press **FUNC** again to stop the IMU stream and start the
FOXEER M10Q-250 UBX test. Each later press switches tests. GPS UART pin
order and baud rate are configurable in **MT-07 hardware tests** in
`idf.py menuconfig`.

To plot the stream, close the ESP-IDF monitor and run the plotter from
`hwtest_mt07_telmod/`.

```sh
python -m pip install pyserial matplotlib
python tools/plot_bmi270.py --port COM5
```

### Capture CAN in SavvyCAN

In **MT-07 GVRET bridge**, choose the transport, CAN bitrate, and CAN mode.
The defaults are **native USB serial**, **500 kbps**, and **listen-only**.
Active CAN is available for bench use.

```sh
cd gvret_mt07_telmod
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

| Transport | SavvyCAN connection |
| --- | --- |
| USB | Choose **Serial Connection (GVRET)** and open the board's serial port. |
| Wi-Fi | Attach the external antenna and set a WPA2 passphrase in `menuconfig` before building. After flashing, join `MT07-GVRET` and choose **Network connection (GVRET)** at `192.168.4.1:23`. |

### Stream GPS and IMU over BLE

Build and flash the [BLE sensor test](bletest_mt07_telmod/README.md), then
connect to **MT07-BLE** in nRF Connect for Mobile. Subscribe to the GPS and
IMU characteristics to see both streams.

### Stream estimated lean angle

Build and flash the [telemetry firmware](firmware_mt07_telmod/README.md),
configure the IMU mounting angles, and keep the assembly still at startup.
Connect to **MT07-LEAN** in nRF Connect and subscribe to the lean
characteristic ending in `783b0004`.

## GVRET protocol

The bridge implements the binary GVRET subset used by SavvyCAN for one
Classic CAN bus, **bus 0**. USB serial and Wi-Fi TCP carry the same byte
stream. The host sends `E7` to enable capture output. Commands start with
`F1` followed by an opcode, and replies use the same prefix and opcode.
Multi-byte values are little-endian.

### GVRET commands and bridge behavior

| Opcode | Request | Bridge behavior |
| --- | --- | --- |
| `00` | Send a Classic CAN frame | In active CAN mode, submits valid bus 0 requests to TWAI. Listen-only mode ignores these requests. There is no GVRET reply. |
| `01` | Time sync | Returns the low 32 bits of device uptime in microseconds. |
| `05` | Set CAN bus configuration | Consumes the request without changing settings. Configure bitrate and CAN mode in `menuconfig`. |
| `06` | Read CAN bus configuration | Returns bus 0's configured bitrate and flags. The flag byte is `11` in listen-only mode or `01` in active mode. The bus 1 fields are zero. |
| `07` | Read device information | Returns bridge build number 1 and zeroes for the remaining device fields. |
| `09` | Keepalive | Replies `F1 09 DE AD`. |
| `0C` | Count CAN buses | Replies `F1 0C 01`, indicating one bus. |
| `0D` | Read extra bus parameters | Returns 15 zero bytes after `F1 0D`, indicating no SWCAN or LIN buses. |

All byte values above are hexadecimal unless described as counts or build
numbers. The parser also consumes the GPIO output (`04`), single-wire mode
(`08`), system type (`0A`), and echo (`0B`) requests without acting on them.
The bridge supports standard and extended Classic CAN data frames with
0–8 data bytes. Remote frames are filtered, and CAN FD is outside this subset.

### CAN frame layout

Both directions use opcode `00`. The top bit of the 32-bit wire ID marks
a 29-bit extended CAN identifier.

| Direction | Bytes in wire order |
| --- | --- |
| Bridge → host | `F1 00`, timestamp (4 bytes), CAN ID (4 bytes), bus/length (1 byte), data (0–8 bytes), `00` |
| Host → bridge | `F1 00`, CAN ID (4 bytes), bus (1 byte), length (1 byte), data (0–8 bytes). SavvyCAN appends a `00` trailer, which the bridge discards. |

In a capture packet, the high nibble of the bus/length byte holds the bus
number and the low nibble holds the payload length. The timestamp is the
low 32 bits of the bridge's microsecond uptime and wraps after about 71.6
minutes. For example, a bus 0 frame with standard ID `0x123`, payload
`AA BB`, and timestamp `0x04030201` is encoded as:

```text
F1 00 01 02 03 04 23 01 00 00 02 AA BB 00
```

[Bridge implementation](gvret_mt07_telmod/main/bridge.c) ·
[GVRET binary protocol reference](https://github.com/collin80/M2RET/blob/master/CommProtocol.txt) ·
[SavvyCAN GVRET client](https://github.com/collin80/SavvyCAN/blob/master/connections/gvretserial.cpp)

## Documentation

The [hardware-test firmware overview](hwtest_mt07_telmod/README.md) covers
the boot sequence and source files. The [GVRET bridge guide](gvret_mt07_telmod/README.md)
covers transport settings, CAN behavior, and the bridge internals.
The [BLE sensor test guide](bletest_mt07_telmod/README.md) covers the Android
setup and GATT payloads.
The [lean EKF math guide](firmware_mt07_telmod/lean_ekf.md) explains the
estimator equations, GPS aiding, and BLE status values.

Run `doxygen Doxyfile` inside any firmware project and open
`doc/html/index.html`. Each project generates its own reference in a
Git-ignored `doc/` folder.
