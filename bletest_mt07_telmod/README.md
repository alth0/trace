# MT-07 BLE sensor test

This ESP-IDF project runs the BMI270 and FOXEER M10Q-250 together and sends
read-only telemetry to Android over a custom NimBLE GATT service. It uses
the same sensor sources as the `hwtest_mt07_telmod`.
Sampling starts at boot. Build defaults match the ESP32-S3 board's
16 MB flash and no PSRAM.

## Flash and connect

Attach the board's external antenna and connect USB-C. In an ESP-IDF 6.1.1
terminal, from this project directory, run:

```sh
idf.py build
idf.py -p COM5 flash monitor
```

Replace `COM5` with the board's USB serial port. If needed, use
`idf.py menuconfig` → **MT-07 hardware tests** to change the GPS UART baud
rate or swap TX and RX. The defaults are ESP32 TX GPIO17, RX GPIO18, and
115200 baud. Use 19200 baud or faster for the 10 Hz GPS test.

1. Open **nRF Connect for Mobile** on Android, scan, and connect to **MT07-BLE**.
2. Expand the service ending in `783b0001`.
3. Enable notifications on the characteristic ending in `783b0002` for IMU
   and `783b0003` for GPS. Notifications appear as hexadecimal values.
4. Move the board to see IMU changes. GPS can report satellites and fix status
   before coordinates are available. The GPS characteristic starts updating
   only after the first checksum-valid UBX-NAV-PVT response.

This lab test allows an unpaired nearby client to read data, including GPS
position. Use it where that is acceptable.

## GATT payloads

The service UUID is `4d740700-92b6-4ceb-91e2-9214783b0001`. Its read and
notify characteristics end in `783b0002` (IMU), `783b0003` (GPS position), and
`783b0005` (GPS replay). All fields are little-endian. The payloads fit
the default ATT MTU of 23. Timestamps are milliseconds of
ESP32 uptime at sampling and wrap at 32 bits.

| Characteristic | Offset | Field |
| --- | ---: | --- |
| IMU, 16 bytes, up to 60 Hz | 0 | Timestamp, uint32 |
| | 4 | Accelerometer X/Y/Z, three int16 values. Multiply by 4/32768 for g. |
| | 10 | Gyroscope X/Y/Z, three int16 values. Multiply by 1000/32768 for °/s. |
| GPS, 20 bytes, up to 10 Hz | 0 | Timestamp, uint32 |
| | 4 | Latitude, int32 in 10⁻⁷ degrees |
| | 8 | Longitude, int32 in 10⁻⁷ degrees |
| | 12 | Altitude above mean sea level, int32 in mm |
| | 16 | Ground speed, uint16 in cm/s, clamped to 0–65535 |
| | 18 | Fix flags, uint8. Bits 0–3 contain the UBX fix type and bit 7 indicates a valid position. |
| | 19 | Satellites used in the solution, uint8 |
| GPS replay, 20 bytes, up to 10 Hz | 0 | Timestamp, uint32 |
| | 4 | GPS time of week in milliseconds, uint32 with position validity in bit 31 |
| | 8 | North velocity, int32 in mm/s |
| | 12 | East velocity, int32 in mm/s |
| | 16 | Receiver speed accuracy, uint32 in mm/s |

The GPS position, altitude, and speed fields are zero when bit 7 is clear.
The read value is the latest published sample. Each sensor keeps only its most
recent pending sample. The IMU samples at 100 Hz and the BLE timer publishes
the latest sample at a nominal 60 Hz. The GPS is configured in volatile RAM
to send a new UBX-NAV-PVT message every 100 ms. BLE publishes each new GPS
sample received. The phone's BLE connection determines when notifications
are delivered.

## Capture data for offline EKF replay

1. Connect to **MT07-BLE** in nRF Connect for Android and enable notifications
   on `783b0002` and `783b0005`. Wait for GPS notifications and keep the
   motorcycle still for at least one second so the replay can initialize.
2. Record the session, then open the nRF Connect log and export it as a text
   file. Use one device boot per log. The GPS replay stream includes invalid
   fixes so the filter can suspend aiding.
3. Run this command from the BLE test project with Python and a native
   GCC-compatible compiler.

   ```sh
   python ../firmware_mt07_telmod/tools/replay_lean_ekf.py ride.log --output ride_lean.csv
   ```

Use `--cc` for a compiler outside your PATH. If the IMU is mounted at an
angle, pass the same roll, pitch, and yaw offsets in degrees as in the
lean firmware with `--mount ROLL PITCH YAW`. The output contains elapsed
seconds, roll and pitch in degrees, and the
[aiding status](../firmware_mt07_telmod/lean_ekf.md#initialization-and-reporting).
Blank angles mean the filter is waiting to initialize.

Replay uses the firmware EKF with the samples that reached the phone,
including their original ESP32 timestamps. The BLE IMU stream is nominally
60 Hz and can have gaps.

## Source files and API documentation

| File | Role |
| --- | --- |
| `main/main.c` | Starts NimBLE and the shared BMI270 and GPS tasks. |
| `main/ble_telemetry.c` | Handles advertising, GATT reads, and notifications. The NimBLE host task copies each sensor's latest queued sample into the corresponding characteristic. |
| `main/telemetry_payload.c` | Encodes the three binary GATT payloads shown above. |

Run `doxygen Doxyfile` from this project directory and open
`doc/html/index.html` to browse the API reference.
