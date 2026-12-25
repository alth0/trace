# Hardware test

Flash `hwtest_mt07_telmod` for initial bench bring-up. Connect via USB-C and watch the ESP-IDF serial monitor. [Build and flash](Getting-Started.md#build-and-flash) · [Hardware reference](Hardware.md)

## Boot checks and FUNC

1. STAT flashes during the one-second startup wait.
2. The firmware reads BMI270 chip ID `0x24` over SPI and submits a Classic CAN frame with ID `0x123` to the TWAI controller in self-test mode at 500 kbit/s. This checks local driver startup and frame submission. Verify actual bus wiring and reception independently.
3. STAT toggles every 500 ms while waiting for FUNC if both checks succeeded. A failed check changes the interval to 100 ms. Read the log for the failing component.
4. Press FUNC to start the IMU stream with STAT on. Keep the board still for the blocking BMI270 retrim at stream startup. Release and press FUNC again to select the GPS test. Each later press toggles the test. [Main state loop](../hwtest_mt07_telmod/main/main.c) · [CRT procedure](03-Hardware-Mounting-and-Calibration.md#bmi270-component-re-trimming)

## Live IMU plot

The BMI270 is configured for 100 Hz with ranges of ±8 g and ±1000 °/s. The driver prints a row when both sensors report fresh data. CSV columns are `t_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps`.

Close the serial monitor and run this from `hwtest_mt07_telmod`. Use the board's native serial port in place of `COM5`.

```sh
python -m pip install pyserial matplotlib
python tools/plot_bmi270.py --port COM5
```

[IMU driver](../components/bmi270_imu/bmi270_imu.c) · [Serial plotter](../tools_mt07_telmod/diagnostics/plot_bmi270.py)

## GPS test

Use **Board & Pinout Mapping** to set UART and pin order. Use **GNSS / GPS Receiver** to set baud rate and polling period. [Menuconfig](Menuconfig.md) Defaults are GPIO17 TX, GPIO18 RX and 115200 baud. TX and RX refer to the ESP32-S3.

The polled test enables UBX output in receiver RAM and sends a `UBX-NAV-PVT` poll about once per second. It parses checksum-valid NAV-PVT responses. A no-fix response confirms communication. A valid position adds coordinates, mean sea level altitude and ground speed. If no valid NAV-PVT arrives for five seconds, the driver logs a warning and resends its configuration. Use bletest or the telemetry firmware for periodic 10 Hz output. [GPS driver](../components/gps_ubx/gps_ubx.c) · [BLE test](BLE-Telemetry.md#connect-to-the-ble-test)
