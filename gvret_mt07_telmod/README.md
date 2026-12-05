# MT-07 GVRET bridge

This standalone ESP-IDF project exposes the MT-07 board's SN65HVD230 and
ESP32-S3 TWAI controller as GVRET bus 0. CAN TX uses GPIO4 and CAN RX uses
GPIO5. Flashing the bridge replaces the application currently on the board.

## Configure, build, and flash

From this directory in an ESP-IDF 6.1.1 terminal, run:

```sh
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

Replace `COM5` with the board's native USB serial port. In **MT-07 GVRET
bridge**, choose a transport and a CAN operating mode.

| Setting | Choices |
| --- | --- |
| GVRET transport | **Native USB serial** (default), or **Wi-Fi access point and TCP** |
| CAN operating mode | **Listen-only capture** (default), or **Active CAN for bench use** |
| CAN bitrate | **500 kbps** by default. Change it to match the bus before building. |

## Connect SavvyCAN

**USB.** Choose **Serial Connection (GVRET)** and open the board's USB port.
Application logs use UART0, leaving the USB port for binary GVRET data.

**Wi-Fi.** Attach the external antenna to the board's U.FL connector. In
`menuconfig`, select **Wi-Fi access point and TCP** and set a
WPA2 passphrase of 8 to 63 bytes before building. The default AP name is
`MT07-GVRET`. After flashing, join that network, then choose
**Network connection (GVRET)** in SavvyCAN and enter `192.168.4.1` as the host.
SavvyCAN uses TCP port 23. The bridge handles one TCP client at a time.
The AP is hosted by the board and requires no router. Keep the passphrase
private because GVRET applies no separate authentication after Wi-Fi association.

## CAN behavior

- Listen-only mode neither transmits nor acknowledges CAN frames.
- Active mode acknowledges CAN traffic and accepts host transmit requests on
  bus 0. It holds one outstanding TX request and drops additional requests
  while that request is pending.
- The configured bitrate is reported to SavvyCAN. Host bus-setting requests
  do not change the build-time settings.
- Both transports support Classic CAN standard and extended data frames.
  Remote frames are filtered. The RAM queue drops new samples if the reader
  falls behind. Use a recent SavvyCAN build for zero-length data frames.

## Bridge internals

At startup, the bridge initializes the selected USB or TCP transport and
starts the on-chip TWAI controller. The receive interrupt timestamps CAN data
frames in microseconds and pushes them into a 128-frame queue. The main loop
decodes incoming GVRET commands and, once the host enables streaming, sends
captured frames in batches of up to 32. Disconnecting or accepting a new TCP
client clears the queued frames and parser state.

Run `doxygen Doxyfile` from this directory to generate the API reference at
`build/doxygen/html/index.html`. The reference covers the GVRET parser,
TWAI receive callback, bench transmit path, and shared transport API.

See the [GVRET wire protocol](https://github.com/collin80/M2RET/blob/master/CommProtocol.txt)
and [SavvyCAN serial and TCP implementation](https://github.com/collin80/SavvyCAN/blob/master/connections/gvretserial.cpp).
