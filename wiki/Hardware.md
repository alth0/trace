# Hardware

The [KiCad project](../kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pro)
contains the [schematic](../kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_sch)
and [PCB layout](../kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pcb). The
repository also includes the [parts list](../kicad_mt07_telmod/mt07-esp32s3-telmod.csv)
and [LCSC cart](../kicad_mt07_telmod/LCSCCart.csv).

| Subsystem | Board design |
| --- | --- |
| MCU and radio | ESP32-S3-WROOM-1U-N16, 16 MB flash, no PSRAM, U.FL antenna connector |
| IMU | Bosch BMI270 on SPI, supplied by a TPS7A2033 low-noise 3.3 V LDO |
| CAN | SN65HVD230 transceiver with ESD protection and switchable 120 Ω termination |
| GPS | FOXEER M10Q-250 on a four-pin JST-XH header with 5 V power and 3.3 V UART signals |
| Power | 12 V input via Molex Micro-Fit 3.0, with polyfuse, TVS protection, and a TPS54302 buck converter. The diode-OR circuit accepts USB-C and motorcycle power. |
| Expansion | Five-pin JST-XH header with GND, GPIO6, GPIO7, 5 V, and 3V3 |
| Controls | Native USB-C, STAT LED, and BOOT, RESET, and FUNC buttons |

## Firmware pin assignments

The table gives directions from the ESP32-S3's point of view. Check the
schematic and your harness before connecting anything.

| Signal | GPIO |
| --- | ---: |
| CAN TX | 4 |
| CAN RX | 5 |
| BMI270 SPI chip select | 10 |
| BMI270 SPI MOSI | 11 |
| BMI270 SPI SCK | 12 |
| BMI270 SPI MISO | 13 |
| FUNC, active low | 14 |
| GPS UART1 TX → receiver RX | 17 |
| GPS UART1 RX ← receiver TX | 18 |
| STAT LED | 21 |

The three sensor firmware projects offer a TX/RX swap for UART1. Set the
firmware UART baud rate to match the actual receiver. The default is
115200 baud. See the [GPS bench check](Hardware-Test.md#gps-test).

The antenna connector is used for BLE and Wi-Fi. In CAN bench setups,
check bus polarity, ground, bitrate, and whether the board should provide
one of the termination resistors. Keep active CAN use on an isolated bench
bus and follow the [safety guidance](../README.md#safety-and-liability).
