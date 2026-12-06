# GVRET bridge

The `gvret_mt07_telmod` application connects SavvyCAN to the ESP32-S3 TWAI
controller and SN65HVD230 transceiver. It exposes one Classic CAN bus,
**bus 0**, over native USB serial or a Wi-Fi access point and TCP socket.
The [wire protocol](GVRET-Protocol.md) is the same on both transports.

## Configure and flash

Build the bridge from `gvret_mt07_telmod` in an ESP-IDF 6.1.1 terminal.

```sh
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

In **MT-07 GVRET bridge**, select the transport, CAN operating mode, and
bitrate. The defaults are native USB serial, listen-only capture, and
500 kbps. Match the bitrate to the bus. Active mode is for an isolated
bench bus. See [Safety and liability](../README.md#safety-and-liability).

## Connect SavvyCAN

| Transport | SavvyCAN setup |
| --- | --- |
| Native USB | Close the monitor. Add **Serial Connection (GVRET)** and select the board's native USB port. The bridge sends logs through UART0 and GVRET through USB. |
| Wi-Fi TCP | Attach the external antenna. Set an 8–63 byte WPA2 passphrase before building, then join the board's AP, `MT07-GVRET` by default. Add **Network connection (GVRET)** and enter `192.168.4.1:23`. |

The AP is hosted by the board. It allows one TCP client at a time and
defaults to Wi-Fi channel 6. Keep the passphrase private. The GVRET
connection itself has no additional authentication.

## CAN behavior

- Listen-only mode captures frames without transmitting or acknowledging them.
- Active mode acknowledges CAN traffic and accepts valid host transmit
  requests on bus 0. Only one transmit request can be outstanding.
- The bridge captures standard and extended Classic CAN data frames with
  zero to eight data bytes. It filters remote frames. Use a recent SavvyCAN
  build when capturing zero-length frames.
- Incoming frames are timestamped in the receive callback and queued. A
  128-frame queue absorbs bursts, and the foreground loop sends up to 32
  frames per batch. If the host falls behind, new frames may be dropped.
- Disconnecting or accepting a new TCP client clears queued frames and
  parser state. SavvyCAN has to enable binary streaming on the new session.

See [bridge.c](../gvret_mt07_telmod/main/bridge.c) for TWAI and GVRET
handling and [transport.c](../gvret_mt07_telmod/main/transport.c) for the
USB and TCP implementations.
