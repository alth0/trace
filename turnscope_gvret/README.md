# TurnScope GVRET bridge

This ESP-IDF project exposes Classic CAN bus 0 to SavvyCAN over native USB Serial/JTAG or Wi-Fi TCP. The default is native USB, listen-only mode and 500 kbit/s. Select the transport under **BLE & Wireless Telemetry**. Set CAN mode and bitrate under **CAN / TWAI Bus Interface**. [Menuconfig](../wiki/Menuconfig.md) [Build and connect](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/GVRET-Bridge.md) · [Wire protocol](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/GVRET-Protocol.md)

The SN65HVD230's **TX_EN1** jumper provides hardware transmit control independently of the firmware setting. Active transmission requires both the bench-only active mode and a bridged **TX_EN1**. Use **TERM1** only for end termination. [CAN hardware](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Hardware.md#can-jumpers)

For the API reference, run `doxygen Doxyfile` and open `doc/html/index.html`.
