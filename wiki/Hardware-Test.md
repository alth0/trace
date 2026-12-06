# Hardware test

Use `hwtest_mt07_telmod` for the first bench check. Follow the
[build and flash instructions](Getting-Started.md#build-and-flash) and
watch the ESP-IDF serial monitor.

## Boot checks and FUNC

1. STAT flashes during the one-second startup wait.
2. The firmware reads the BMI270 chip ID (`0x24`) over SPI and queues a
   Classic CAN frame in TWAI self-test mode at 500 kbps. The transmit
   status checks the local test path. Check bus wiring and reception
   separately on a bench before using the CAN interface.
3. While waiting for FUNC, STAT toggles every 500 ms if both tests succeeded
   or every 100 ms if either reports an error.
4. The first FUNC press turns STAT on and starts the BMI270 CSV stream.
   Release and press FUNC again to select the GPS test. Each later press
   switches tests.

## Live IMU plot

The BMI270 is configured for 100 Hz with ranges of ±4 g and ±1000 °/s. A
sample is printed when both sensors report fresh data. The serial CSV
columns are `t_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps`.

Close the ESP-IDF monitor, then run the plotter from `hwtest_mt07_telmod`.
Use the board's serial port in place of `COM5`.

```sh
python -m pip install pyserial matplotlib
python tools/plot_bmi270.py --port COM5
```

## GPS test

Open **MT-07 hardware tests** in `idf.py menuconfig` to choose the UART1
pin order and baud rate. The default is ESP32 TX GPIO17, RX GPIO18, and
115200 baud. Use the swapped pin order when the harness reverses the pair.

The test configures UBX output in volatile receiver RAM and polls
`UBX-NAV-PVT` about once a second. A checksum-valid response with no fix
still verifies communication. A valid position adds coordinates, mean sea
level altitude, and ground speed. If requests time out, check power, TX/RX
crossover, and baud rate. Use the [BLE sensor test](BLE-Telemetry.md#connect-to-the-ble-test)
when you need 10 Hz navigation updates.

## Implementation

| Area | Source and ESP-IDF facilities |
| --- | --- |
| Boot, STAT, and FUNC | [main.c](../hwtest_mt07_telmod/main/main.c) uses GPIO and FreeRTOS delays and ticks. |
| BMI270 | [bmi270_imu.c](../hwtest_mt07_telmod/main/bmi270_imu.c) uses SPI master transfers and microsecond delays. |
| GPS | [gps_ubx.c](../hwtest_mt07_telmod/main/gps_ubx.c) configures UART1 and parses UBX frames. |
| CAN check | [can_transceiver_test.c](../hwtest_mt07_telmod/main/can_transceiver_test.c) configures the on-chip TWAI node in self-test mode. |

See [Doxygen and API documentation](Documentation.md#doxygen-and-api-documentation)
for function-level reference.
