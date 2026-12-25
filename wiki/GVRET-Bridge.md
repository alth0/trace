# GVRET bridge

`gvret_mt07_telmod` exposes one Classic CAN bus (bus 0) to SavvyCAN over native USB Serial/JTAG or Wi-Fi TCP. The ESP32-S3 TWAI node connects to the SN65HVD230 on GPIO4 TX and GPIO5 RX. Both transports use the same [GVRET binary protocol](GVRET-Protocol.md). [Board connectors and jumpers](Hardware.md)

## Configure and flash

Use an ESP-IDF 6.1.1 terminal in `gvret_mt07_telmod`. Set the target on a fresh configuration, then open **MT07 Telemetry Hardware & Firmware Configuration** in menuconfig.

```sh
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

| Setting | Default and use |
| --- | --- |
| **GVRET transport** | **Native USB Serial/JTAG**. Select **Wi-Fi access point and TCP** for a network connection. |
| **TWAI operating mode** | **Listen-only**. Use **Normal (active bench bus)** only on an isolated bench bus with `TX_EN1` bridged. |
| **Classic CAN bitrate** | 500 kbps. Match the bus. |
| Wi-Fi AP settings | SSID `MT07-GVRET`, channel 6. Set an 8–63 byte WPA2 passphrase before building. An empty passphrase prevents the AP from starting. |

[Menuconfig](Menuconfig.md) · [Safety and liability](../README.md#safety-and-liability)

## Connect SavvyCAN

| Transport | SavvyCAN setup |
| --- | --- |
| Native USB | Close the monitor and select **Serial Connection (GVRET)** on the board's native USB port. GVRET uses USB Serial/JTAG. Logging is configured on UART0. |
| Wi-Fi TCP | Attach the external antenna, join the board's AP and select **Network connection (GVRET)**. Connect to `192.168.4.1:23` with the ESP-IDF AP defaults. The firmware logs the active address on startup. |

The Wi-Fi AP accepts one associated station and the bridge handles one TCP client at a time. WPA2 protects AP access. GVRET has no additional authentication. A new TCP client starts with an empty capture queue and parser state. SavvyCAN must enable binary streaming for the new session. [Transport implementation](../gvret_mt07_telmod/main/transport.c)

## CAN behavior

- Listen-only mode receives without transmitting or acknowledging. Leave `TX_EN1` open for hardware receive-only operation. Use `TERM1` only if the board provides bus-end termination. [CAN jumpers](Hardware.md#can-jumpers)
- Active mode accepts valid bus 0 transmit requests and enables acknowledgments. The bridge drops requests received while a prior transmission is outstanding.
- **Acknowledged receive (no host frame transmission)** enables CAN acknowledgments and controller error signaling with `TX_EN1` bridged. Host frame transmission requests are discarded.
- The capture supports standard and extended Classic CAN data frames with up to eight bytes, including zero-length payloads. The bridge filters remote frames.
- The receive callback timestamps and queues frames. The 128-entry queue absorbs bursts and the main loop sends up to 32 captures per batch. A full queue can drop frames. [TWAI and GVRET implementation](../gvret_mt07_telmod/main/bridge.c)

## Diagnose reception

Connect to the GVRET Wi-Fi access point and close SavvyCAN. From the repository root run:

```powershell
python tools_mt07_telmod/diagnostics/check_can.py --duration 20
```

The checker enables capture and requests controller status once per second. It reports received and encoded frames, frames parsed from the wire, queue drops, bus error events, receiver and transmitter error counters, and the last error flags. Rising receive errors with no received frames indicate a CAN-layer problem. Received frames with no encoded or wire frames indicate a capture or transport problem. A listen-only receiver may have frozen hardware error counters. [TWAI documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/twai.html)

[GVRET protocol](GVRET-Protocol.md) · [Troubleshooting](Troubleshooting.md#hardware-and-can)
