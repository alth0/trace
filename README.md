# MT-07 Telemetry Logger

<p align="center"><img width="358" height="441" alt="image" src="https://github.com/user-attachments/assets/61b7dc77-39fa-42b0-841a-6dbf153399a4" />


Custom ESP32-S3 telemetry and data logging PCB built for a 2025 Yamaha MT-07.

## Hardware

- **MCU:** ESP32-S3-WROOM-1U-N16 (16 MB flash, U.FL connector for external antenna)
- **IMU:** Bosch BMI270 over SPI, supplied by a dedicated low-noise 3.3V LDO (`TPS7A2033`)
- **CAN:** `SN65HVD230` transceiver with ESD protection and a switchable 120 Ω termination jumper
- **GPS:** Foxeer M10Q-250 connected via a 4-pin JST-XH header (5V supply, 3.3V UART)
- **Power:** 12V MOLEX Micro-Fit 3.0 bike input with polyfuse, TVS protection, and a `TPS54302` buck converter. Diode-ORing allows simultaneous USB-C and bike power without backfeeding.
- **Expansion:** 5-pin JST-XH header exposing `GND`, `IO6`, `IO7`, `5V`, and `3V3`
- **Misc:** Native USB-C (flashing & debug console), onboard status LED, and `BOOT` / `RESET` / `FUNC` (programmable) buttons

## Firmware

- The current firmware state contains a basic IMU test and transmits a CAN frame to test transceiver functionality
