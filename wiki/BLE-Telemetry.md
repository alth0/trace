# BLE telemetry

The BLE sensor test advertises as **MT07-BLE**. The telemetry firmware advertises as **MT07-LEAN** and adds roll, pitch and calibration. Both use a shared NimBLE GATT implementation with one concurrent connection. The characteristics are accessible to nearby unpaired clients. [GATT implementation](../components/ble_telemetry/ble_telemetry.c)

## Connect to the BLE test

1. Flash `bletest_mt07_telmod` and attach the external antenna. Sampling starts at boot. Under **GNSS / GPS Receiver**, set the receiver's UART baud rate. Set the host UART and pins under **Board & Pinout Mapping**. At the default 10 Hz, NAV-PVT alone requires 10000 baud. Use a higher baud for other messages. [Menuconfig](Menuconfig.md) [Build and flash](Getting-Started.md#build-and-flash) · [Pinout](Hardware.md#firmware-pin-assignments)
2. Connect to **MT07-BLE** in nRF Connect and subscribe to `783b0002` and `783b0003` for raw IMU and GPS position. Subscribe to `783b0005` as well for replay input. The first checksum-valid PVT packet can arrive before a position fix.
3. For file recording, disconnect nRF Connect and use **bletest → Connect** in the Android app. [Android recording](Android-and-Windows.md#record-from-the-board)

## GATT characteristics

The board service is `4d740700-92b6-4ceb-91e2-9214783b0001`. Replace its final four hexadecimal digits with the value below for a characteristic UUID.

| UUID ending | Value | MT07-BLE | MT07-LEAN | Payload size | Access and cadence |
| --- | --- | --- | --- | ---: | --- |
| `0002` | Raw IMU | Yes | Yes | 16 | Read / notify, nominal 60 Hz |
| `0003` | GPS position | Yes | Yes | 20 | Read / notify, up to 10 Hz |
| `0004` | EKF orientation | — | Yes | 9 | Read / notify, nominal 60 Hz |
| `0005` | GPS input for replay | Yes | Yes | 20 | Read / notify, up to 10 Hz |
| `0006` | Mounting calibration | — | Yes | 11 | Read / notify on updates. Write `01` to start. |
| `0007` | CAN batch | If enabled | — | 4 + 21 × frame count | Notify on queued frames |
| `0008` | Engine RPM and gear | — | Yes | 8 | Read / notify, up to 60 Hz with CAN traffic |
| `0009` | Gyro sensitivity calibration | — | Yes | 9 | Read / notify on updates. Write `01` to run stationary CRT. |
| `000a` | Battery voltage | — | Yes | 7 | Read / notify, nominal 5 Hz |

Reads return the latest value. The 100 Hz BMI270 stream and 10 Hz UBX stream are sampled into latest-value queues for BLE publication. Rates observed on the phone depend on timing and delivery.

### Wire fields

All multi-byte fields are little-endian. The fixed-size telemetry packets below begin with a 32-bit device uptime in milliseconds. Layouts use Python's `struct` notation.

| UUID ending | Layout | Fields after uptime |
| --- | --- | --- |
| `0002` | `<I6h` | Raw accel X/Y/Z and gyro X/Y/Z. Scale accel by `8/32768` for g and gyro by `1000/32768` for °/s. Raw counts use sensor axes and the configured ±8 g accelerometer range. |
| `0003` | `<IiiiHBB` | Latitude, longitude (10⁻⁷ degrees), altitude (mm MSL), ground speed (cm/s, clamped to uint16), fix type (bits 0–3) with validity (bit 7), satellites used. |
| `0004` | `<IhhB` | Roll and pitch (signed centidegrees), aiding code. Positive is right lean and nose-up pitch. |
| `0005` | `<IIiiI` | GPS time of week (ms, bits 0–30) with position validity (bit 31), north/east velocity (mm/s), receiver speed accuracy (mm/s). |
| `0006` | `<IhhhB` | Applied roll and pitch and configured yaw (signed centidegrees), calibration state. |
| `0008` | `<IHBB` | Whole RPM, gear (0 neutral, 1–6, 255 unknown), CAN data validity (0 or 1). The publisher takes the latest CAN reading every 16.667 ms. After 500 ms without a matching frame it publishes RPM 0 and gear 255. |
| `0009` | `<I5B` | Trim X/Y/Z (7-bit register values), state, applied trim flag. States 0 factory, 1 checking stationarity, 2 CRT running, 3 saved, 4 rejected, 5 restored. |
| `000a` | `<IHB` | Battery millivolts, validity (0 or 1). GPIO1 (ADC1 channel 0) uses calibrated 12 dB attenuation, 16 samples per measurement and divider factor 122/22. |

Invalid GPS position packets zero the position, altitude and speed fields. Fix type, satellite count and GPS replay metadata remain available. Calibration states are 0 idle, 1 collecting, 2 applied and reinitializing, 3 complete and 4 rejected. Uninitialized lean output carries zero angles and aiding code 0. [Aiding codes](02-Sensor-Fusion-and-EKF.md#aiding-codes) · [Sensor serializers](../components/ble_telemetry/telemetry_payload.c) · [Mounting calibration](03-Hardware-Mounting-and-Calibration.md)

### CAN notification

In bletest, `CONFIG_MT07_BLE_CAN_CAPTURE` defaults to enabled. Subscribe to `783b0007` to enable listen-only TWAI capture on bus 0. Unsubscribing stops it. The default is 500 kbit/s. Select another bitrate or Normal mode under **CAN / TWAI Bus Interface**.

A packet begins with the four-byte unsigned board drop count since subscription, followed by up to ten Classic CAN data frames. Each record is `<QIB8s`, with 64-bit device uptime in µs, ID with the extended-frame flag in bit 31, DLC and eight padded data bytes. The capture needs ATT MTU ≥28 to fit one frame including ATT overhead. Check the app's drop count on a busy bus. [CAN capture](../bletest_mt07_telmod/main/can_capture.c) · [CAN jumper settings](Hardware.md#can-jumpers)

[Home](Home.md) · [Android and Windows](Android-and-Windows.md)
