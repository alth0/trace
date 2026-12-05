# MT-07 Telemetry Logger

<p align="center"><img width="358" height="441" alt="MT-07 telemetry logger PCB" src="https://github.com/user-attachments/assets/61b7dc77-39fa-42b0-841a-6dbf153399a4" /></p>


Custom ESP32-S3 telemetry and data logging PCB built for a 2025 Yamaha MT-07.

## Repository layout

- [`firmware_mt07_telmod/`](firmware_mt07_telmod/) contains the ESP-IDF firmware, serial plotting tool, and Doxygen configuration.
- [`gvret_mt07_telmod/`](gvret_mt07_telmod/) contains the standalone USB and Wi-Fi CAN bridge for SavvyCAN.
- [`kicad_mt07_telmod/`](kicad_mt07_telmod/) contains the KiCad project, schematics, PCB layout, and production files.

## Hardware

- **MCU:** ESP32-S3-WROOM-1U-N16 (16 MB flash, U.FL connector for external antenna)
- **IMU:** Bosch BMI270 over SPI, supplied by a dedicated low-noise 3.3V LDO (`TPS7A2033`)
- **CAN:** `SN65HVD230` transceiver with ESD protection and a switchable 120 Ω termination jumper
- **GPS:** Foxeer M10Q-250 connected via a 4-pin JST-XH header (5V supply, 3.3V UART)
- **Power:** 12V MOLEX Micro-Fit 3.0 bike input with polyfuse, TVS protection, and a `TPS54302` buck converter. Diode-ORing allows simultaneous USB-C and bike power without backfeeding.
- **Expansion:** 5-pin JST-XH header exposing `GND`, `IO6`, `IO7`, `5V`, and `3V3`
- **Misc:** Native USB-C (flashing & debug console), onboard status LED, and `BOOT` / `RESET` / `FUNC` (programmable) buttons

## Firmware

The firmware runs a BMI270 chip-ID check over SPI and queues one CAN frame at
500 kbps in TWAI self-test mode. While waiting for **FUNC**, the **STAT** LED
blinks slowly if both checks pass or rapidly if either reports an error.

Press **FUNC** to start motion streaming. The accelerometer and gyroscope are
configured for 100 Hz, and the serial console prints CSV rows with a timestamp
in milliseconds, acceleration in g, and angular velocity in degrees per second.

### Build and flash

Open an ESP-IDF terminal. The project's dependency lockfile records ESP-IDF
6.1.1 and the ESP32-S3 target. Connect the board over USB-C and replace
`COM5` with its serial port.

```sh
cd firmware_mt07_telmod
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

### Plot motion data

Close the serial monitor to free the port, then run these commands from
`firmware_mt07_telmod` and press **FUNC** on the board.

```sh
python -m pip install pyserial matplotlib
python tools/plot_bmi270.py --port COM5
```

### Firmware documentation

See the [firmware overview](firmware_mt07_telmod/docs/firmware.md) for the boot
sequence and source guide. Run `doxygen Doxyfile` from `firmware_mt07_telmod`
to generate the API reference at `build/doxygen/html/index.html`.
