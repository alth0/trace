# MT-07 Hardware Test Firmware

The MT-07 hardware-test firmware uses the ESP32-S3 to check the BMI270
motion sensor and CAN interface at boot. Pressing FUNC starts a serial stream
of accelerometer and gyroscope data.

## Startup sequence

1. @ref app_main() flashes the STAT LED (GPIO21) during the one-second startup wait.
2. @ref bmi270_test_connection() checks the BMI270 chip ID over SPI.
   @ref can_transceiver_self_test() queues a CAN frame in self-test mode.
3. STAT toggles every 500 ms if both checks succeed, or every 100 ms if either
   reports an error. FUNC is an active-low input on GPIO14.
4. A debounced FUNC press turns STAT on and starts @ref bmi270_start_stream().

## Source guide

| Area | Source | ESP-IDF APIs |
| --- | --- | --- |
| Startup and status | @ref main.c | GPIO configuration and level reads/writes, FreeRTOS delays and ticks |
| Motion sensor | @ref bmi270_imu.c | SPI master transfers and microsecond delays |
| CAN self-test | @ref can_transceiver_test.c | On-chip TWAI node creation, enablement, and transmission |

See @ref bmi270_start_stream() for the CSV format and sample units.
The host-side `tools/plot_bmi270.py` script plots these samples from a serial port.
