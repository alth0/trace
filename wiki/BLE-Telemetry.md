# BLE telemetry

The BLE sensor test advertises as **TRACE-BLE**. The telemetry firmware advertises as **TRACE-Core** and adds roll, pitch and calibration. Both use a shared NimBLE GATT implementation with one concurrent connection. The characteristics are accessible to nearby unpaired clients. [GATT implementation](../components/ble_telemetry/ble_telemetry.c)

## Connect to the BLE test

1. Flash `trace_bletest` and attach the external antenna. Sampling starts at boot. Under **GNSS / GPS Receiver**, set the receiver's UART baud rate. Set the host UART and pins under **Board & Pinout Mapping**. At the default 10 Hz, NAV-PVT alone requires 10000 baud. Use a higher baud for other messages. [Menuconfig](Menuconfig.md) [Build and flash](Getting-Started.md#build-and-flash) · [Pinout](Hardware.md#firmware-pin-assignments)
2. Connect to **TRACE-BLE** in nRF Connect and subscribe to `783b0002` and `783b0003` for raw IMU and GPS position. Subscribe to `783b0005` as well for replay input. The first checksum-valid PVT packet can arrive before a position fix.
3. For file recording, disconnect nRF Connect and use **bletest → Connect** in the Android app. [Android recording](Android-and-Windows.md#record-from-the-board)

## GATT characteristics

The board service is `4d740700-92b6-4ceb-91e2-9214783b0001`. Replace its final four hexadecimal digits with the value below for a characteristic UUID.

| UUID ending | Value | TRACE-BLE | TRACE-Core | Payload size | Access and cadence |
| --- | --- | --- | --- | ---: | --- |
| `0002` | Raw IMU | Yes | Yes | 16 | Read / notify, Core 100 Hz, BLE test 60 Hz |
| `0003` | GPS position | Yes | Yes | 20 | Read / notify, up to 10 Hz |
| `0004` | EKF orientation | — | Yes | 9 | Read / notify, nominal 100 Hz |
| `0005` | GPS input for replay | Yes | Yes | 20 | Read / notify, up to 10 Hz |
| `0006` | Mounting calibration | — | Yes | 11 | Read / notify on updates. Write `01` to start. |
| `0007` | CAN batch | If enabled | — | 4 + 21 × frame count | Notify on queued frames |
| `0008` | Engine RPM and gear | — | Yes | 8 | Read / notify, up to 60 Hz with CAN traffic |
| `0009` | Gyro sensitivity calibration | — | Yes | 9 | Read / notify on updates. Write `01` to run stationary CRT. |
| `000a` | Battery voltage | — | Yes | 7 | Read / notify, nominal 5 Hz |
| `000b` | Fast offset compensation | — | Yes | 15 | Read / notify on updates. Write `01` to run accelerometer and gyro FOC after CRT. |
| `000c` | Vehicle CAN snapshot | — | Yes | 20 | Read / notify, up to 20 Hz |

Reads return the latest value. Core samples the BMI270 at 200 Hz and publishes the latest IMU and attitude values at up to 100 Hz. GNSS updates arrive at up to 10 Hz. The separate BLE test firmware samples the IMU at 100 Hz and schedules notifications at 60 Hz. Rates observed on the phone depend on timing and delivery.

### Wire fields

All multi-byte fields are little-endian. The fixed-size telemetry packets below begin with a 32-bit device uptime in milliseconds. Layouts use Python's `struct` notation.

| UUID ending | Layout | Fields after uptime |
| --- | --- | --- |
| `0002` | `<I6h` | Raw accel X/Y/Z and gyro X/Y/Z. Scale accel by `8/32768` for g and gyro by `1000/32768` for °/s. Core samples at ±500 °/s internally and rescales the gyro to a fixed ±1000 °/s for BLE. Accelerometer counts use the configured range, normally ±8 g. Both are in sensor axes. |
| `0003` | `<IiiiHBB` | Latitude, longitude (10⁻⁷ degrees), altitude (mm MSL), ground speed (cm/s, clamped to uint16), fix type (bits 0–3) with validity (bit 7), satellites used. |
| `0004` | `<IhhB` | Roll and pitch (signed centidegrees), aiding code. Positive is right lean and nose-up pitch. |
| `0005` | `<IIiiI` | GPS time of week (ms, bits 0–30) with position validity (bit 31), north/east velocity (mm/s), receiver speed accuracy (mm/s). |
| `0006` | `<IhhhB` | Applied roll and pitch and configured yaw (signed centidegrees), calibration state. |
| `0008` | `<IHBB` | Whole RPM (CAN ID `0x27C`, big-endian bytes 0–1 × 100 / 256, rounded), gear (0 neutral, 1–6, 7 between gears, 255 unknown), CAN data validity (0 or 1). The publisher takes the latest CAN reading every 16.667 ms. After 500 ms without a matching frame it publishes RPM 0 and gear 255. |
| `0009` | `<I5B` | Trim X/Y/Z (7-bit register values), state, applied trim flag. States 0 factory, 1 checking stationarity, 2 CRT running, 3 saved, 4 rejected, 5 restored. |
| `000a` | `<IHB` | Battery millivolts, validity (0 or 1). GPIO1 (ADC1 channel 0) uses calibrated 12 dB attenuation, 16 samples per measurement and divider factor 122/22. |
| `000b` | `<I3b3hBB` | Signed accelerometer X/Y/Z offsets, signed gyro X/Y/Z offsets (register units), state, applied flag. States 0 idle, 1 checking level/stationarity, 2 running, 3 saved, 4 rejected, 5 restored, 6 CRT required. |
| `000c` | `<IH5B4HB` | Vehicle snapshot validity mask, packed ECU gear/TCS, packed PWR/status flags, rear pulses, raw coolant and air temperatures, rear and front wheel speeds, APS, TPS, commanded TPS. See the table below. |

### Decoded MT-07 CAN telemetry

The telemetry firmware receives standard Classic CAN frames in acknowledged receive mode by default. Bridge `TX_EN1` for physical acknowledgments. Select Listen-only in menuconfig for passive capture. The decoder updates the latest values from each matching frame in the receive ISR. The RPM/gear characteristic remains capped at 60 Hz and the extended snapshot at 20 Hz, regardless of received frame rate. The snapshot timestamp is the publication time. Each signal's validity bit clears when its source times out. [CAN decoder](../trace_core/main/vehicle_can_decode.c)

| CAN ID | Signal | Decoding | Snapshot validity bit |
| --- | --- | --- | --- |
| `0x27C` | RPM, gear, ECU gear, TCS, PWR, rear pulses, starter | RPM as above. Gear byte 4 & 7, ECU gear byte 3 >> 5, TCS (byte 3 >> 1) & 15, PWR (byte 4 >> 6) + 1, pulses byte 2 (per 10 ms, 46/revolution), starter byte 3 bit 0 | 0 |
| `0x27C` | First start | Byte 6 bit 7, when present | 1 |
| `0x383` | Legacy brake | Ignored by current firmware (unavailable on the tested MT-07) | 2 reserved |
| `0x512` | Coolant, air | Bytes 0 and 1 respectively, raw × 0.625 − 30 °C | 3 |
| `0x751` | Neutral switch | Byte 6: 0x60/0x70 neutral, 0x00 in gear. Displayed when RPM is zero | 4 |
| `0x756` | Rear wheel speed | ((b3 >> 4) << 12) \| ((b1 & 15) << 8) \| (b0 & 240) \| (b2 >> 4), raw / 100 km/h | 5 |
| `0x758` | APS | ((b7 & 15) << 12) \| ((b6 & 15) << 8) \| b5, raw × 100 / 31672 % | 6 |
| `0x758` | TPS | ((b0 >> 4) << 8) \| b2, raw × 100 / 2310.4 % | 7 |
| `0x759` | Commanded TPS | (b0 & 240) \| (b2 >> 4), raw × 100 / 144.4 % | 8 |
| `0x765` | Front wheel speed | ((b0 >> 4) << 12) \| ((b2 >> 4) << 8) \| ((b6 >> 4) << 4) \| (b3 & 15), raw / 100 km/h | 9 |
| `0x76E` | Dash PWR | Byte 1 + 1 for valid mode 1–4 | 10 |
| IMU + APS | Virtual brake | Grade-compensated forward acceleration with hysteresis | 11 |

The validity mask is little-endian uint16 at offset 4. Byte 6 holds ECU gear (bits 0–2) and TCS (bits 3–6). Byte 7 holds PWR minus one (bits 0–1), dash PWR minus one (bits 2–3), starter (bit 4), first start (bit 5), virtual brake (bit 6, valid only with mask bit 11; historical validity bit 2 remains reserved) and neutral (bit 7). Bytes 8–10 hold pulses, raw coolant and raw air. Unsigned little-endian 16-bit values at offsets 11, 13, 15 and 17 hold rear speed, front speed, APS and TPS. Byte 19 holds commanded TPS. Data with a cleared validity bit is unavailable. The virtual brake estimate uses grade-compensated IMU X and valid APS, engages at -3.0 m/s² below 5% APS, and releases at -2.1 m/s² or 6% APS after a 100 ms hold. It is an inferred deceleration event. Connect displays inferred braking only when mask bit 11 is valid. Timeout is 500 ms for the fast signals, 3500 ms for temperatures and 2000 ms for dash PWR.

Invalid GPS position packets zero the position, altitude and speed fields. Fix type, satellite count and GPS replay metadata remain available. Calibration states are 0 idle, 1 collecting, 2 applied and reinitializing, 3 complete and 4 rejected. Uninitialized lean output carries zero angles and aiding code 0. [Aiding codes](02-Sensor-Fusion-and-EKF.md#aiding-codes) · [Sensor serializers](../components/ble_telemetry/telemetry_payload.c) · [Mounting calibration](03-Hardware-Mounting-and-Calibration.md)

For the seven characteristic payload types stored in binary ride recordings, see the [.mlog binary format specification](MT07-Binary-Format.md).

### CAN notification

In bletest, `CONFIG_MT07_BLE_CAN_CAPTURE` defaults to enabled. Subscribe to `783b0007` to enable listen-only TWAI capture on bus 0. Unsubscribing stops it. The default is 500 kbit/s. Select another bitrate or Normal mode under **CAN / TWAI Bus Interface**.

A packet begins with the four-byte unsigned board drop count since subscription, followed by up to ten Classic CAN data frames. Each record is `<QIB8s`, with 64-bit device uptime in µs, ID with the extended-frame flag in bit 31, DLC and eight padded data bytes. The capture needs ATT MTU ≥28 to fit one frame including ATT overhead. Check the app's drop count on a busy bus. [CAN capture](../trace_bletest/main/can_capture.c) · [CAN jumper settings](Hardware.md#can-jumpers)

[Home](Home.md) · [Android and Windows](Android-and-Windows.md)
