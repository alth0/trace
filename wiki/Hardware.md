# Hardware reference

The PCB is designed around the 2025 Yamaha MT-07 electrical architecture. Verify the motorcycle-side connector pinout and CAN termination before installation; adapting to another vehicle requires a separate hardware and signal-layout review.

Use the KiCad project for net names, connector numbering and footprint orientation. [Project](../trace_hardware/trace-core.kicad_pro) · [Top-level schematic](../trace_hardware/trace-core.kicad_sch) · [PCB layout](../trace_hardware/trace-core.kicad_pcb) · [Parts list](../trace_hardware/trace-core.csv) · [LCSC cart](../trace_hardware/LCSCCart.csv)

| Subsystem | Board implementation |
| --- | --- |
| MCU | ESP32-S3-WROOM-1U with an external antenna connector. The ESP-IDF defaults select 16 MB flash without PSRAM. |
| Power | The J1 USB-C and J2 vehicle paths feed the diode-OR circuit. J3 links `MT_12V` at J2 to `MT_12V_IN` on the power sheet. The vehicle path includes a polyfuse, TVS and TPS54302 buck. The `VCC_5V` rail feeds the AP2112K-3.3 for `3V3_ESP` and the TPS7A2033 for `3V3_IMU`. [Power schematic](../trace_hardware/main_input_with_oring_and_buckconv.kicad_sch) |
| IMU | BMI270 with SPI and a separate 3.3 V rail. INT1 drives GPIO9 high on data ready. The ESP32-S3 detects the rising edge with both internal pulls disabled. [IMU schematic](../trace_hardware/imu.kicad_sch) |
| CAN | SN65HVD230 plus PESD1CAN protection, switchable 120 Ω termination and a transmit-enable jumper. [CAN schematic](../trace_hardware/can_transceiver.kicad_sch) |
| GPS | External FOXEER M10Q-250 on GPS1, with `VCC_5V`, ground and logic-level UART. [UART driver](../components/gps_ubx/gps_ubx.c) |

## Connectors

| Connector | Pin assignment |
| --- | --- |
| J1, USB-C | USB power and native USB Serial/JTAG, D− on GPIO19 and D+ on GPIO20. |
| J2, Molex Micro-Fit 3.0 | 1 `MT_12V`, 2 GND, 3 `CAN_P` (CAN H), 4 `CAN_N` (CAN L). |
| GPS1, four-pin JST-XH | 1 GND, 2 `GPS_RX` (receiver TX), 3 `GPS_TX` (receiver RX), 4 `VCC_5V`. Signal directions apply with the default firmware pin assignment. |
| ACC1, five-pin JST-XH | 1 GND, 2 GPIO6, 3 GPIO7, 4 `VCC_5V`, 5 `3V3_ESP`. |

Identify pin 1 on the PCB and check the mating harness with power disconnected. J2 pin numbers describe the board connector. Confirm the vehicle-side pinout and polarity independently. Use the USB-C bench workflow first. [Safety and liability](../README.md#safety-and-liability) · [Build and flash](Getting-Started.md#build-and-flash)

## Firmware pin assignments

Directions are relative to the ESP32-S3.

| Signal | GPIO |
| --- | ---: |
| TWAI TX / RX | 4 / 5 |
| BMI270 SPI2 CS / MOSI / SCK / MISO / INT1 | 10 / 11 / 12 / 13 / 9 |
| FUNC, active low | 14 |
| GPS UART1 TX / RX, default | 17 / 18 |
| STAT, active high | 21 |
| BOOT, active low | 0 |

RESET pulls `CHIP_PU` low. The three sensor applications default to UART1 and use 8N1. Set the UART controller and GPIOs under **Board & Pinout Mapping**. The swapped setting selects GPIO18 TX and GPIO17 RX. The telemetry firmware probes and configures 230400 baud. In hwtest and bletest, set the ESP32 UART to the receiver's current baud rate under **GNSS / GPS Receiver** (default 115200). Select 230400 there if the receiver retained the telemetry profile. [Menuconfig](Menuconfig.md) · [GPS bench check](Hardware-Test.md#gps-test)

## CAN jumpers

- **TX_EN1** open lets R13 pull the SN65HVD230's RS pin high for hardware receive-only operation. Bridging it grounds RS and enables the driver. For physical CAN acknowledgments, bridge `TX_EN1` and select **Acknowledged receive** (the telemetry firmware default). GVRET data frame transmission requires **Normal (active bench bus)**. [CAN schematic](../trace_hardware/can_transceiver.kicad_sch) · [SN65HVD230 datasheet, §10.4](https://www.ti.com/lit/ds/symlink/sn65hvd230.pdf) · [GVRET setup](GVRET-Bridge.md)
- **TERM1** pins 1–2 add the board's 120 Ω resistor between CAN H and CAN L. Leave the jumper open when the board is a tap on an already terminated bus. Pin 3 is unconnected in the PCB layout. [PCB layout](../trace_hardware/trace-core.kicad_pcb)

[Mounting and calibration](03-Hardware-Mounting-and-Calibration.md) · [Home](Home.md)
