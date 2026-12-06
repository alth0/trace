# BLE telemetry

The BLE sensor test (`bletest_mt07_telmod`) publishes raw BMI270 and
FOXEER M10Q-250 data. The [telemetry firmware](Telemetry-Firmware.md) uses
the same NimBLE service for the raw IMU, GPS position, and live EKF output.

## Connect to the BLE test

Attach the antenna, then build and flash `bletest_mt07_telmod` using
[the firmware setup guide](Getting-Started.md#build-and-flash). Sampling
starts at boot. In **MT-07 hardware tests** in `menuconfig`, set the GPS
UART pin order and baud rate if your wiring differs from the defaults in
[Hardware](Hardware.md#firmware-pin-assignments). Use 19200 baud or higher
for headroom at the 10 Hz GPS rate.

In nRF Connect for Android, connect to **MT07-BLE** and enable notifications
under service `783b0001`. Subscribe to `783b0002` and `783b0003` for raw IMU
and GPS position, or `783b0002` and `783b0005` for data to replay offline.
The GPS values start updating after the first checksum-valid
`UBX-NAV-PVT` response, even if the receiver has no fix. To record and
export a CSV from a phone, see [Android and Windows](Android-and-Windows.md).

The NimBLE configuration allows one concurrent connection. Nearby unpaired
clients may read telemetry, including GPS position.

## GATT characteristics

The real board advertises service `4d740700-92b6-4ceb-91e2-9214783b0001`.
All characteristics use the same UUID prefix and the suffixes below.
Each value supports reads and notifications. Reads return the latest value.

| Suffix | Value | MT07-BLE | MT07-LEAN | Bytes | Nominal rate |
| --- | --- | --- | --- | ---: | ---: |
| `783b0002` | Raw IMU | Yes | Yes | 16 | 60 Hz |
| `783b0003` | GPS position | Yes | Yes | 20 | 10 Hz |
| `783b0004` | Live EKF orientation | | Yes | 9 | 60 Hz |
| `783b0005` | GPS input for replay | Yes | | 20 | 10 Hz |

All fields are little-endian. Each packet starts with ESP32 uptime in
milliseconds as an unsigned 32-bit integer. The board samples the BMI270
at 100 Hz and publishes the latest IMU value at 60 Hz nominally. The
receiver's 10 Hz navigation output is configured in volatile RAM.
Connection timing and queue overwrites can affect actual delivery.

### Wire fields

| Value | Offset | Type | Field |
| --- | ---: | --- | --- |
| All | 0 | uint32 | Device uptime in ms |
| IMU | 4 | 3 × int16 | Acceleration X/Y/Z. Multiply by 4/32768 for g. |
| IMU | 10 | 3 × int16 | Gyroscope X/Y/Z. Multiply by 1000/32768 for °/s. |
| GPS position | 4, 8 | int32 each | Latitude and longitude in 10⁻⁷ degrees |
| GPS position | 12 | int32 | Mean sea level altitude in mm |
| GPS position | 16 | uint16 | Ground speed in cm/s, clamped to 0–65535 |
| GPS position | 18 | uint8 | UBX fix type in bits 0–3, position validity in bit 7 |
| GPS position | 19 | uint8 | Satellites used in the solution |
| GPS replay | 4 | uint32 | GPS time of week in ms in bits 0–30, position validity in bit 31 |
| GPS replay | 8, 12 | int32 each | North and east velocity in mm/s |
| GPS replay | 16 | uint32 | Receiver speed accuracy in mm/s |
| Lean | 4, 6 | int16 each | Roll and pitch in hundredths of a degree. Positive means right lean and nose up. |
| Lean | 8 | uint8 | EKF aiding status |

Invalid GPS position packets contain zero coordinates, altitude, and speed.
Fix type, satellites, and GPS replay metadata are still available. The lean
stream sends zero angles while the EKF is uninitialized. The
[aiding codes](Telemetry-Firmware.md#aiding-and-limitations) also appear in
the desktop replay output.

The serializers are in
[telemetry_payload.c](../bletest_mt07_telmod/main/telemetry_payload.c).
[ble_telemetry.c](../bletest_mt07_telmod/main/ble_telemetry.c) runs the
NimBLE GATT service and notification timer. See the
[u-blox M10 interface description](https://content.u-blox.com/sites/default/files/documents/u-blox-M10-SPG-5.21_InterfaceDescription_UBXDOC-304424225-20430.pdf)
for the receiver protocol.
