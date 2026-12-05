# MT-07 Telemetry Logger

A custom ESP32-S3 board for a 2025 Yamaha MT-07. The repository contains the
KiCad design and two ESP-IDF applications for the same board. Use the
telemetry firmware to check the hardware and plot motion live, or flash the
GVRET bridge to capture Classic CAN traffic in SavvyCAN.

<p align="center">
  <img width="358" height="441" alt="MT-07 telemetry logger PCB" src="https://github.com/user-attachments/assets/61b7dc77-39fa-42b0-841a-6dbf153399a4" />
</p>

## Projects

| Project | What it contains |
| --- | --- |
| [Telemetry firmware](firmware_mt07_telmod/) | Boot-time hardware checks, BMI270 streaming, and a Python serial plotter |
| [GVRET bridge](gvret_mt07_telmod/README.md) | Classic CAN capture over USB serial or Wi-Fi TCP for SavvyCAN |
| [KiCad hardware](kicad_mt07_telmod/) | [Project file](kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pro), schematics, [PCB layout](kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pcb), and production files |

To open both firmware projects and the hardware folder in VS Code, use the
[repository workspace](mt07-esp32s3-telmod.code-workspace).

## Hardware

| Subsystem | Components and connections |
| --- | --- |
| Microcontroller | ESP32-S3-WROOM-1U-N16 with 16 MB flash and a U.FL connector for an external antenna |
| Motion sensor | Bosch BMI270 over SPI, powered by a dedicated low-noise TPS7A2033 3.3 V LDO |
| CAN | SN65HVD230 transceiver with ESD protection and switchable 120 Ω termination |
| GPS | Foxeer M10Q-250 on a 4-pin JST-XH header with 5 V power and 3.3 V UART |
| Power | 12 V motorcycle input via Molex Micro-Fit 3.0, with polyfuse, TVS protection, and a TPS54302 buck converter. Diode-ORing allows both USB-C and bike power to be connected. |
| Expansion | 5-pin JST-XH header exposing `GND`, `IO6`, `IO7`, `5V`, and `3V3` |
| Controls and USB | Native USB-C for flashing and the debug console, STAT LED, and BOOT, RESET, and FUNC buttons |

## Quick start

Use an **ESP-IDF 6.1.1** terminal and connect the board over USB-C. The
commands below start from the repository root. Replace `COM5` with the board's
serial port. Flashing either project replaces the application currently on the board.

### Stream motion data

```sh
cd firmware_mt07_telmod
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

At boot, the firmware checks the BMI270 chip ID and queues a 500 kbps CAN
self-test frame. While waiting for **FUNC**, **STAT** blinks slowly if both
checks pass and quickly if either reports an error. Press **FUNC** to start
timestamped accelerometer and gyroscope CSV output. Both sensors are
configured for 100 Hz.

To plot the stream, close the ESP-IDF monitor and run the plotter from
`firmware_mt07_telmod/`.

```sh
python -m pip install pyserial matplotlib
python tools/plot_bmi270.py --port COM5
```

### Capture CAN in SavvyCAN

```sh
cd gvret_mt07_telmod
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

In **MT-07 GVRET bridge**, choose the transport, CAN bitrate, and CAN mode.
The defaults are **native USB serial**, **500 kbps**, and **listen-only**.
Active CAN is available for bench use.

| Transport | SavvyCAN connection |
| --- | --- |
| USB | Choose **Serial Connection (GVRET)** and open the board's serial port. |
| Wi-Fi | Attach the external antenna and set a WPA2 passphrase in `menuconfig` before building. After flashing, join `MT07-GVRET` and choose **Network connection (GVRET)** at `192.168.4.1:23`. |

## Documentation

The [telemetry firmware overview](firmware_mt07_telmod/docs/firmware.md) covers
the boot sequence and source files. The [GVRET bridge guide](gvret_mt07_telmod/README.md)
covers transport settings, CAN behavior, and the bridge internals.

Run `doxygen Doxyfile` inside either firmware project and open
`doc/html/index.html`. Each project generates its own reference in a
Git-ignored `doc/` folder.
