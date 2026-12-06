# GVRET bridge

`gvret_mt07_telmod` exposes one Classic CAN bus (bus 0) to SavvyCAN over native USB Serial/JTAG or Wi-Fi TCP. The ESP32-S3 TWAI node connects to the SN65HVD230 on GPIO4 TX and GPIO5 RX. Both transports use the same [GVRET binary protocol](GVRET-Protocol.md). [Board connectors and jumpers](Hardware.md)

## Configure and flash

Use an ESP-IDF 6.1.1 terminal in `gvret_mt07_telmod`. Set the target on a fresh configuration, then select **MT-07 GVRET bridge** in menuconfig.

```sh
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

| Setting | Default and use |
| --- | --- |
| **GVRET transport** | **Native USB serial**. Select **Wi-Fi access point and TCP** for a network connection. |
| **CAN operating mode** | **Listen-only capture**. Use **Active CAN for bench use** only on an isolated bench bus with `TX_EN1` bridged. |
| **CAN bitrate in bits per second** | 500,000 bit/s. Match the bus. |
| Wi-Fi AP settings | SSID `MT07-GVRET`, channel 6. Set an 8–63 byte WPA2 passphrase before building. An empty passphrase prevents the AP from starting. |

[Kconfig](../gvret_mt07_telmod/main/Kconfig.projbuild) · [Safety and liability](../README.md#safety-and-liability)

## Connect SavvyCAN

| Transport | SavvyCAN setup |
| --- | --- |
| Native USB | Close the monitor and select **Serial Connection (GVRET)** on the board's native USB port. GVRET uses USB Serial/JTAG. Logging is configured on UART0. |
| Wi-Fi TCP | Attach the external antenna, join the board's AP and select **Network connection (GVRET)**. Connect to `192.168.4.1:23` with the ESP-IDF AP defaults. The firmware logs the active address on startup. |

The Wi-Fi AP accepts one associated station and the bridge handles one TCP client at a time. WPA2 protects AP access. GVRET has no additional authentication. A new TCP client starts with an empty capture queue and parser state. SavvyCAN must enable binary streaming for the new session. [Transport implementation](../gvret_mt07_telmod/main/transport.c)

## CAN behavior

- Listen-only mode receives without transmitting or acknowledging. Leave `TX_EN1` open for hardware receive-only operation. Use `TERM1` only if the board provides bus-end termination. [CAN jumpers](Hardware.md#can-jumpers)
- Active mode accepts valid bus 0 transmit requests and enables acknowledgments. The bridge drops requests received while a prior transmission is outstanding.
- The capture supports standard and extended Classic CAN data frames with up to eight bytes, including zero-length payloads. The bridge filters remote frames.
- The receive callback timestamps and queues frames. The 128-entry queue absorbs bursts and the main loop sends up to 32 captures per batch. A full queue can drop frames. [TWAI and GVRET implementation](../gvret_mt07_telmod/main/bridge.c)

[GVRET protocol](GVRET-Protocol.md) · [Troubleshooting](Troubleshooting.md#hardware-and-can)
