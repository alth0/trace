# MT-07 Hardware Test Firmware

The MT-07 hardware-test firmware uses the ESP32-S3 to check the BMI270
motion sensor and CAN interface at boot. FUNC selects live motion data or a
FOXEER M10Q-250 GNSS test.

## Startup sequence

1. @ref app_main() flashes the STAT LED (GPIO21) during the one-second startup wait.
2. @ref bmi270_test_connection() checks the BMI270 chip ID over SPI.
   @ref can_transceiver_self_test() queues a CAN frame in self-test mode.
3. STAT toggles every 500 ms if both checks succeed, or every 100 ms if either
   reports an error. FUNC is an active-low input on GPIO14.
4. The first FUNC press turns STAT on and starts @ref bmi270_start_stream().
5. Release and press FUNC again to stop the CSV stream and start @ref gps_run_test().
   Each later press switches between the motion and GPS tests.

## GPS test

The GPS test uses UART1 at **115200 baud** by default. From the ESP32-S3's
point of view, **TX is GPIO17** and **RX is GPIO18**. Connect those pins to
GPS RX and GPS TX respectively. If the board wiring reverses the pair,
select **TX GPIO18, RX GPIO17** under **MT-07 hardware tests** in
`idf.py menuconfig`. The same menu lets you match the module's actual baud rate.

The test enables UBX output in the receiver's volatile RAM and polls
**UBX-NAV-PVT** once a second. It validates each frame's checksum and logs
fix type and satellite count. With a valid position it also logs
latitude, longitude, mean sea level altitude, and ground speed. A frame
with no fix confirms that the module is communicating. A timeout instead
points to a power, UART pin order, baud rate, or receiver configuration issue.
Only binary UBX frames are decoded. The IMU CSV plotter is for the motion test.

See the [u-blox M10 UBX interface description](https://content.u-blox.com/sites/default/files/documents/u-blox-M10-SPG-5.21_InterfaceDescription_UBXDOC-304424225-20430.pdf).

## Source guide

| Area | Source | ESP-IDF APIs |
| --- | --- | --- |
| Startup and status | @ref main.c | GPIO configuration and level reads/writes, FreeRTOS delays and ticks |
| Motion sensor | @ref bmi270_imu.c | SPI master transfers and microsecond delays |
| GPS receiver | @ref gps_ubx.c | UART1 polling and UBX-NAV-PVT parsing |
| CAN self-test | @ref can_transceiver_test.c | On-chip TWAI node creation, enablement, and transmission |

See @ref bmi270_start_stream() for the CSV format and sample units.
The host-side `tools/plot_bmi270.py` script plots these samples from a serial port.
