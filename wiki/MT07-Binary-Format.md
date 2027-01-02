# MotoLog v1 binary file format

**Extension:** `.mlog`  
**Version:** 1 (`0x01`)  
**Byte order:** little-endian  
**Media type:** `application/octet-stream`

This specification describes the binary recordings produced by the MT-07 Android and Windows companions and consumed by the mobile replay, Windows replay, Python EKF replay and web replay dashboard. It defines the on-disk bytes, their physical meanings, and compatibility requirements for an independent implementation.

## 1. File structure

The file is a stream of consecutive, fixed-width typed records. All values are binary integers. There is no alignment padding between fields or records, and signed integers use two's complement.

### Header (8 bytes)

| File offset | Size | Type | Value |
| ---: | ---: | --- | --- |
| 0 | 7 | ASCII | `MT07LOG` |
| 7 | 1 | `uint8` | `0x01`, format version |

Exact header bytes:

```text
4D 54 30 37 4C 4F 47 01
```

The header is written once at the beginning. There is no record count, file length field, start date, device identifier, compression, encryption, per-record checksum, index or end-of-file record. A header-only file is structurally valid but contains no telemetry.

### Record structure

Starting at file offset 8, repeat until EOF:

| Record offset | Size | Type | Description |
| ---: | ---: | --- | --- |
| 0 | 1 | `uint8` | Tag: bit 7 is the event-marker flag, bits 0–6 identify the record type. |
| 1 | Type-dependent | bytes | Exact fixed-length BLE characteristic payload, including its timestamp. |

```text
tag_byte = kind | (0x80 if marked else 0)
kind     = tag_byte & 0x7F
marked   = (tag_byte & 0x80) != 0
```

Every payload begins with an unsigned 32-bit device timestamp in milliseconds. There is no separate per-record length field. The reader must know the length associated with `kind` before reading the next record.

### Complete v1 record type registry

The `struct` formats below use Python's standard little-endian sizes (`<`), which also specify a portable layout for other languages. Payload sizes exclude the tag. Record sizes include it.

| Kind | Marked tag | BLE UUID suffix | Payload layout | Payload bytes | Record bytes | Content |
| --- | --- | --- | --- | ---: | ---: | --- |
| `0x02` | `0x82` | `0002` | `<I6h` | 16 | 17 | Raw IMU |
| `0x03` | `0x83` | `0003` | `<IiiiHBB` | 20 | 21 | GPS position |
| `0x04` | `0x84` | `0004` | `<IhhB` | 9 | 10 | Recorded attitude |
| `0x05` | `0x85` | `0005` | `<IIiiI` | 20 | 21 | GPS velocity for EKF replay |
| `0x06` | `0x86` | `0006` | `<IhhhB` | 11 | 12 | Mounting calibration |
| `0x08` | `0x88` | `0008` | `<IHBB` | 8 | 9 | Engine RPM and gear |
| `0x0C` | `0x8C` | `000c` | `<IH5B4HB` | 20 | 21 | Extended vehicle CAN snapshot |

Integer notation throughout this document:

| Type | Width | Python `struct` | Range |
| --- | ---: | --- | --- |
| `uint8` | 1 | `B` | 0–255 |
| `int16` | 2 | `h` | −32768–32767 |
| `uint16` | 2 | `H` | 0–65535 |
| `int32` | 4 | `i` | −2147483648–2147483647 |
| `uint32` | 4 | `I` | 0–4294967295 |

Other tags are unsupported by the current v1 recording readers. Since records have implicit lengths, an unknown tag cannot be safely skipped. Report it as an unsupported or corrupted record, including its file offset.

The live BLE service UUID is `4d740700-92b6-4ceb-91e2-9214783b0001`. The stored tag corresponds to the low seven bits of each characteristic's final byte. The UUID itself is not stored. [Windows protocol decoder](../trace_tools/trace_connect_windows/Protocol.cs) · [Python record registry](../trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py)

## 2. Payload layouts and conversion rules

**All offsets in this section are relative to the beginning of the payload**, immediately after the tag. To obtain an offset from the beginning of a record, add 1. The timestamp at offset 0 is common to all seven layouts.

### 2.1 Raw IMU (`0x02`)

16 bytes, `<I6h`.

| Payload offset | Size | Type | Field | Units |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime, ms |
| 4 | 2 | `int16` | `ax_raw` | Native accelerometer X count |
| 6 | 2 | `int16` | `ay_raw` | Native accelerometer Y count |
| 8 | 2 | `int16` | `az_raw` | Native accelerometer Z count |
| 10 | 2 | `int16` | `gx_raw` | BLE-scaled gyroscope X count |
| 12 | 2 | `int16` | `gy_raw` | BLE-scaled gyroscope Y count |
| 14 | 2 | `int16` | `gz_raw` | BLE-scaled gyroscope Z count |

The readings use the BMI270 sensor axes before mounting rotation. Core scales the gyroscope counts for BLE after passing the original sample to the EKF. By default, INT1 triggers a single 12-byte read of the accelerometer and gyro. The sample timestamp records the rising edge in milliseconds on the device uptime clock. Timeout recovery uses the read time if no edge was captured. Hardware compensation already applied by the sensor is inherent in these readings.

Convert each signed count using the full-scale values encoded on the wire.

```text
acceleration_g    = accel_raw * accel_range_g / 32768
acceleration_m_s2 = acceleration_g * 9.80665
angular_rate_dps  = gyro_raw * gyro_range_dps / 32768
angular_rate_rad_s = angular_rate_dps * pi / 180
```

For current Core recordings, use 8 g and 1000 °/s in these conversion formulas. The sensor runs at ±500 °/s, but Core rescales gyro counts to ±1000 °/s before BLE transmission. Supported menuconfig ranges are ±2, ±4, ±8 and ±16 g, and ±125, ±250, ±500, ±1000 and ±2000 °/s. Older captures may use ±4 g. The file carries no range, ODR, filter configuration or axis-remapping metadata, so physical conversion requires knowing the recording configuration. At the stock range, `−4096` corresponds to `−1 g` and `32768` would represent the positive full-scale limit. The largest stored signed count is `32767`.

For fusion in motorcycle coordinates, use the sensor-to-body mounting rotation described in §2.5. The firmware's FRD body frame is X forward, Y right, Z down. An upright stationary motorcycle has specific force approximately `(0, 0, −9.80665)` m/s² in that frame. [Sensor serializer](../components/ble_telemetry/telemetry_payload.c) · [Scale constants](../components/bmi270_imu/include/bmi270_scale.h) · [Frame transform](../trace_core/main/lean_imu_frame.h)

### 2.2 GPS position (`0x03`)

20 bytes, `<IiiiHBB`.

| Payload offset | Size | Type | Field | Interpretation |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime at NAV-PVT reception, ms |
| 4 | 4 | `int32` | `latitude_e7` | Latitude, degrees × 10⁷ |
| 8 | 4 | `int32` | `longitude_e7` | Longitude, degrees × 10⁷ |
| 12 | 4 | `int32` | `altitude_mm` | Altitude above mean sea level, mm |
| 16 | 2 | `uint16` | `ground_speed_cm_s` | Scalar ground speed, cm/s |
| 18 | 1 | `uint8` | `fix_flags` | UBX fix type and position validity |
| 19 | 1 | `uint8` | `satellites` | Satellites used in the navigation solution |

```text
fix_type       = fix_flags & 0x0F
position_valid = (fix_flags & 0x80) != 0
latitude_deg   = latitude_e7 / 10000000
longitude_deg  = longitude_e7 / 10000000
altitude_m     = altitude_mm / 1000
speed_m_s      = ground_speed_cm_s / 100
speed_kmh      = ground_speed_cm_s * 0.036
```

Bits 4–6 of `fix_flags` are zero in the current writer. The low nibble contains the raw UBX-NAV-PVT `fixType` value. The validity bit is authoritative. Firmware requires the receiver's valid-fix flag, the absence of the invalid-LLH flag, a fix type between the configured minimum (stock `2`, 2D) and `4`, and the configured minimum satellite count if enabled. A fix type of `3` indicates a 3D fix. Firmware preserves fix type and satellite count even when the solution is invalid.

| Fix type | Receiver meaning |
| ---: | --- |
| 0 | Fix unavailable |
| 1 | Dead reckoning alone |
| 2 | Two-dimensional fix |
| 3 | Three-dimensional fix |
| 4 | Combined GNSS and dead reckoning |
| 5 | Time-only solution |

The remaining nibble values are outside the documented M10 fix-type enumeration. Use the firmware validity flag when consuming position. [u-blox M10 SPG interface description, UBX-NAV-PVT](https://content.u-blox.com/sites/default/files/documents/u-blox-M10-SPG-5.20_InterfaceDescription_UBXDOC-304424225-20128.pdf#page=99)

When `position_valid` is false, the production serializer writes zero latitude, longitude, altitude and speed. Treat those fields as unavailable. When valid, speed is NAV-PVT ground speed in mm/s divided by 10 using integer truncation, clamped to `0…65535` cm/s. A valid zero is a stationary reading. Latitude and longitude are signed for southern and western coordinates.

### 2.3 Recorded attitude (`0x04`)

9 bytes, `<IhhB`.

| Payload offset | Size | Type | Field | Units / interpretation |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime of the corresponding IMU sample, ms |
| 4 | 2 | `int16` | `roll_cdeg` | Roll in hundredths of a degree |
| 6 | 2 | `int16` | `pitch_cdeg` | Pitch in hundredths of a degree |
| 8 | 1 | `uint8` | `aiding` | EKF status enum |

```text
roll_deg  = roll_cdeg / 100
pitch_deg = pitch_cdeg / 100
```

Positive roll is right lean. Negative roll is left lean. Positive pitch is nose-up. These are onboard EKF estimates in the motorcycle frame. They are quantized by rounding the estimated angle to the nearest centidegree.

| Aiding code | Meaning |
| ---: | --- |
| 0 | Initializing or attitude unavailable. The firmware writes zero angles. Display no valid estimate. |
| 1 | Gyro only |
| 2 | Gravity aided |
| 3 | GPS aided |

Codes above 3 are unsupported by the current recorded-attitude replay tool. The packet does not contain yaw, covariance, gyro bias, GPS hold timer, confidence, or the wheelie detector's metrics. [Firmware estimate publication](../trace_core/main/main.c) · [EKF output definition](../trace_core/main/lean_ekf.h)

### 2.4 GPS velocity / replay (`0x05`)

20 bytes, `<IIiiI`.

| Payload offset | Size | Type | Field | Interpretation |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime at NAV-PVT reception, ms |
| 4 | 4 | `uint32` | `epoch_flags` | GPS iTOW in bits 0–30, position validity in bit 31 |
| 8 | 4 | `int32` | `north_mm_s` | North-directed velocity, mm/s |
| 12 | 4 | `int32` | `east_mm_s` | East-directed velocity, mm/s |
| 16 | 4 | `uint32` | `speed_accuracy_mm_s` | Receiver speed accuracy estimate (NAV-PVT `sAcc`), mm/s |

```text
gps_epoch_ms   = epoch_flags & 0x7FFFFFFF
position_valid = (epoch_flags & 0x80000000) != 0
north_m_s      = north_mm_s / 1000
east_m_s       = east_mm_s / 1000
speed_accuracy_m_s = speed_accuracy_mm_s / 1000
horizontal_speed_m_s = hypot(north_m_s, east_m_s)
```

The navigation epoch is GPS time of week, `0…604799999` ms, wrapping every 604800000 ms. It is independent of the device uptime clock. The GPS week number and absolute UTC time are absent. When differentiating GPS velocity, use the positive modular difference between successive epochs within the expected sampling interval. Use device uptime to align GPS records with IMU and attitude records. Never interpret `epoch_flags` directly as a timestamp without masking bit 31.

Velocity and accuracy fields retain their receiver values even when the position-valid bit is clear. Treat an invalid solution as unavailable for aiding. The position and velocity packets originate from the same NAV-PVT sample and carry its same `timestamp_ms` before transmission. Independent notification delivery can separate them in file order or omit one.

The EKF applies an additional speed-accuracy gate, with a stock maximum of 500 mm/s (`0.5 m/s`) in `CONFIG_MT07_GPS_MAX_SPEED_ERROR_MM_S`. Thus a valid GPS flag does not by itself establish that the EKF accepted that sample. [UBX decoder](../components/gps_ubx/gps_ubx.c) · [GPS sample type](../components/gps_ubx/include/gps_sample.h) · [Sensor serializers](../components/ble_telemetry/telemetry_payload.c)

### 2.5 Mounting calibration (`0x06`)

11 bytes, `<IhhhB`.

| Payload offset | Size | Type | Field | Interpretation |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime of calibration state change, ms |
| 4 | 2 | `int16` | `mount_roll_cdeg` | Currently applied sensor-to-motorcycle X rotation, centidegrees |
| 6 | 2 | `int16` | `mount_pitch_cdeg` | Currently applied sensor-to-motorcycle Y rotation, centidegrees |
| 8 | 2 | `int16` | `mount_yaw_cdeg` | Configured sensor-to-motorcycle Z rotation, centidegrees |
| 10 | 1 | `uint8` | `state` | Calibration status enum |

Divide each angle by 100 for degrees. These values describe installation orientation and are separate from the dynamic motorcycle attitude in `0x04` records.

| State | Meaning |
| ---: | --- |
| 0 | Idle (currently applied boot or fallback mounting rotation) |
| 1 | Collecting stationary calibration samples |
| 2 | New mounting roll/pitch applied and attitude estimator reinitializing |
| 3 | Calibration complete and estimator ready |
| 4 | Calibration rejected, previous applied mounting offsets retained |

Both companions prepend the latest available mounting-calibration packet at recording start (unmarked) and record subsequent packets when received. The initial packet may have a much earlier timestamp than the ride, including a timestamp of 0 from boot. Preserve it as metadata. Do not let an unmarked calibration packet extend the ordinary playback timeline.

To reproduce the firmware's sensor-to-body transform, define `r`, `p`, `y` as mount roll, pitch and yaw in radians, and `sr = sin(r)`, `cr = cos(r)`, etc. Multiply the sensor vectors by this matrix, corresponding to `Rz(y) Ry(p) Rx(r)`:

```text
M = [ cy*cp   cy*sp*sr - sy*cr   cy*sp*cr + sy*sr ]
    [ sy*cp   sy*sp*sr + cy*cr   sy*sp*cr - cy*sr ]
    [   -sp              cp*sr              cp*cr ]

accel_body_m_s2 = M @ accel_raw * (accel_range_g / 32768) * 9.80665
gyro_body_rad_s = M @ gyro_raw  * (gyro_range_dps / 32768) * pi / 180
```

The native EKF replay CLI accepts fixed `--mount ROLL PITCH YAW` angles in degrees. It does not automatically apply the calibration metadata or changes during a ride. A separate consumer can implement time-dependent updates using the recorded status and applied angles. [Mounting rotation](../trace_core/main/lean_imu_frame.h) · [Calibration integration](../trace_core/main/main.c)

### 2.6 Engine RPM and gear (`0x08`)

8 bytes, `<IHBB`.

| Payload offset | Size | Type | Field | Interpretation |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime of latest accepted engine CAN frame, or timeout publication time, ms |
| 4 | 2 | `uint16` | `rpm` | Whole engine revolutions per minute |
| 6 | 1 | `uint8` | `gear` | 0 neutral, 1–6 engaged gear, 7 between gears, 255 unknown |
| 7 | 1 | `uint8` | `valid` | 1 valid, 0 unavailable |

RPM is already scaled and rounded by the firmware. From CAN ID `0x27C`, bytes 0–1 form a big-endian unsigned `raw_rpm`; firmware computes `(raw_rpm * 100 + 128) // 256`. The resulting integer RPM is stored little-endian in the file. Gear is `CAN_byte_4 & 7`.

The firmware publishes the latest engine sample at up to 60 Hz. After at least 500 ms without a matching engine message it publishes a timeout record with `valid=0`, `rpm=0` and `gear=255`. `valid=1`, `rpm=0`, `gear=0` is a legitimate engine-off neutral reading. Current companion decoders recognize validity only when the byte equals 1. Treat other validity bytes as unavailable. [Vehicle CAN decoder](../trace_core/main/vehicle_can_decode.c) · [BLE publisher](../components/ble_telemetry/ble_telemetry.c)

### 2.7 Extended vehicle CAN snapshot (`0x0C`)

20 bytes, `<IH5B4HB`.

| Payload offset | Size | Type | Field | Interpretation |
| ---: | ---: | --- | --- | --- |
| 0 | 4 | `uint32` | `timestamp_ms` | Device uptime at snapshot publication, ms |
| 4 | 2 | `uint16` | `valid_mask` | Per-source freshness bitmask |
| 6 | 1 | `uint8` | `gear_tcs` | Packed ECU gear and TCS |
| 7 | 1 | `uint8` | `flags` | Packed power modes and status flags |
| 8 | 1 | `uint8` | `rear_pulses` | Rear wheel pulses per 10 ms frame (46/revolution) |
| 9 | 1 | `uint8` | `water_raw` | Coolant temperature raw count |
| 10 | 1 | `uint8` | `air_raw` | Air temperature raw count |
| 11 | 2 | `uint16` | `rear_speed_raw` | Rear wheel speed ×100 km/h |
| 13 | 2 | `uint16` | `front_speed_raw` | Front wheel speed ×100 km/h |
| 15 | 2 | `uint16` | `aps_raw` | Throttle grip raw count |
| 17 | 2 | `uint16` | `tps_raw` | Throttle valve raw count |
| 19 | 1 | `uint8` | `command_raw` | Commanded throttle valve raw count |

The unaligned 16-bit integers at offsets 11, 13, 15 and 17 must be decoded from bytes; do not rely on native C struct padding or alignment.

#### Packed bytes

| Byte | Bits | Signal | Decode |
| --- | --- | --- | --- |
| `gear_tcs` | 0–2 | ECU gear | `gear_tcs & 7` |
| `gear_tcs` | 3–6 | TCS | `(gear_tcs >> 3) & 15` |
| `gear_tcs` | 7 | Reserved | Current writer sets 0 |
| `flags` | 0–1 | Engine PWR | `(flags & 3) + 1` |
| `flags` | 2–3 | Dash PWR | `((flags >> 2) & 3) + 1` |
| `flags` | 4 | Starter | `(flags & 0x10) != 0` |
| `flags` | 5 | First start | `(flags & 0x20) != 0` |
| `flags` | 6 | Virtual brake | `(flags & 0x40) != 0` when validity bit 11 is set; historical bit 2 is ignored |
| `flags` | 7 | Neutral switch | `(flags & 0x80) != 0` |

ECU gear is a three-bit ECU indication (0 neutral, 1–6 gear, 7 representable). Actual rider-facing gear comes from `0x08`. The recorded representation supports TCS 0–15 and both PWR values 1–4. The MT-07 Street HiL simulator restricts its controls to the supplied motorcycle's operating values of TCS 0/1/2 and PWR 1/2. Keep the bit widths and decoding above so historical or unexpected CAN values can still be read faithfully.

#### Per-source validity

Test `valid_mask & (1 << bit)` before exposing the associated value. A cleared bit means unavailable, even if the corresponding raw bytes contain nonzero values from an earlier CAN frame. Historical recordings can have all eleven validity bits set (`0x07FF`). Current firmware reserves bit 2 and uses bit 11 for the inferred brake signal; the maximum current validity mask is `0x0FFB`. Bits 12–15 are reserved and currently zero.

| Bit | Mask | CAN source | Fields gated by this bit | Firmware timeout |
| ---: | --- | --- | --- | ---: |
| 0 | `0x0001` | `0x27C` | ECU gear, TCS, engine PWR, rear pulses, starter (engine RPM/actual gear published separately in `0x08`) | 500 ms |
| 1 | `0x0002` | `0x27C` | First start | 500 ms |
| 2 | `0x0004` | Legacy `0x383` | Reserved in current firmware (historical brake flag) | — |
| 3 | `0x0008` | `0x512` | Coolant and air temperature | 3500 ms |
| 4 | `0x0010` | `0x751` | Neutral switch | 500 ms |
| 5 | `0x0020` | `0x756` | Rear wheel speed | 500 ms |
| 6 | `0x0040` | `0x758` | Throttle grip (APS) | 500 ms |
| 7 | `0x0080` | `0x758` | Throttle valve (TPS) | 500 ms |
| 8 | `0x0100` | `0x759` | Commanded throttle valve | 500 ms |
| 9 | `0x0200` | `0x765` | Front wheel speed | 500 ms |
| 10 | `0x0400` | `0x76E` | Dash PWR | 2000 ms |
| 11 | `0x0800` | IMU grade compensation + APS | Virtual brake | IMU age <= 250 ms, APS <= 500 ms |

Each bit is set only when its source has been observed and its age is strictly less than its timeout. The snapshot contains the latest values from several independent CAN frames, which may have different acquisition times. Only the snapshot publication timestamp is stored. The publisher runs at 20 Hz and can stop sending repeated all-invalid snapshots after publishing the transition to zero validity. Handle gaps and invalidate stale displayed snapshots; the original mobile and Windows replay views use a 1000 ms per-track staleness threshold for `0x08` and `0x0C`.

#### Physical value scaling

```text
coolant_c       = water_raw * 0.625 - 30
air_c           = air_raw * 0.625 - 30
rear_speed_kmh  = rear_speed_raw / 100.0
front_speed_kmh = front_speed_raw / 100.0
grip_percent    = aps_raw * 100.0 / 31672
valve_percent   = tps_raw * 100.0 / 2310.4
command_percent = command_raw * 100.0 / 144.4
```

Connect reads inferred braking from bit 6 of byte 7 when mask bit 11 is valid. The recorder stores the raw decoded values. Do not clamp them at 100 percent when parsing; a user interface may impose visual limits independently. Neutral has the supplied engine-off switch semantics. Prefer the actual gear field of a valid engine packet during normal riding.

#### Reference CAN-to-snapshot extraction

If generating v1 from raw CAN instead of BLE, the current firmware accepts standard Classic CAN data frames and derives these quantities. `b0` means byte 0 of the CAN payload. The following expressions use unsigned bytes and integer bit arithmetic. `min DLC` is the minimum required by the production decoder for the listed fields.

| CAN ID | Min DLC | Extraction |
| --- | ---: | --- |
| `0x27C` | 5 | `rpm = (((b0 << 8) \| b1) * 100 + 128) // 256`, `gear = b4 & 7`, `ecu_gear = (b3 >> 5) & 7`, `tcs = (b3 >> 1) & 15`, `pwr = (b4 >> 6) + 1`, `rear_pulses = b2`, `starter = b3 & 1` |
| `0x27C` | 7 | `first_start = (b6 >> 7) & 1`. If only 5–6 bytes are present, clear validity bit 1. |
| `0x383` | — | Ignored by current firmware; historical decoder used byte 4 bit 3. |
| `0x512` | 2 | `water_raw = b0`, `air_raw = b1` |
| `0x751` | 7 | `b6` equal to `0x60` or `0x70` means neutral, `0x00` means in gear; another value clears validity bit 4. |
| `0x756` | 4 | `rear_speed_raw = ((b3 >> 4) << 12) \| ((b1 & 0x0F) << 8) \| (b0 & 0xF0) \| (b2 >> 4)` |
| `0x758` | 3 | `tps_raw = ((b0 >> 4) << 8) \| b2` |
| `0x758` | 8 | `aps_raw = ((b7 & 0x0F) << 12) \| ((b6 & 0x0F) << 8) \| b5`. If only 3–7 bytes are present, clear validity bit 6. |
| `0x759` | 3 | `command_raw = (b0 & 0xF0) \| (b2 >> 4)` |
| `0x765` | 7 | `front_speed_raw = ((b0 >> 4) << 12) \| ((b2 >> 4) << 8) \| ((b6 >> 4) << 4) \| (b3 & 0x0F)` |
| `0x76E` | 2 | `pwr_dash = b1 + 1` if `b1 <= 3`; another value clears validity bit 10. |

The PWR values are stored in the packed `flags` byte as one less than their displayed values. [Production decoder](../trace_core/main/vehicle_can_decode.c) · [Snapshot structure and freshness rules](../components/ble_telemetry/include/vehicle_telemetry.h) · [BLE serialization](../components/ble_telemetry/ble_telemetry.c)

## 3. Timestamp semantics, sequencing and event markers

### 3.1 Device timestamps

The timestamp is a `uint32` device uptime in milliseconds, not a host arrival time, Unix epoch, or GPS epoch. It wraps every 4294967296 ms (approximately 49.71 days). The file contains no wall-clock synchronization or boot identifier. Record one device boot per file.

Records retain BLE notification arrival order. Different characteristics can arrive out of chronological order, share the same timestamp, or have different rates. A reader must not assume globally increasing timestamps or reconstruct time by counting samples.

For rollover and slightly reordered packets, use a signed modular delta:

```python
def uptime_delta(timestamp, reference):
    return ((timestamp - reference + 0x80000000) & 0xFFFFFFFF) - 0x80000000
```

For example `uptime_delta(0x0000001E, 0xFFFFFFCD)` is `81` ms. A high-water reference can be advanced only when the signed delta is positive, allowing late packets to retain their earlier times. Store the resulting timeline in a signed 64-bit integer and stable-sort records by unwrapped time for replay. Signed modular comparison is unambiguous over separations shorter than 2³¹ ms (approximately 24.86 days). The existing raw EKF replay uses a single origin and signed differences; keep files well within this span. A reboot or a longer ambiguous gap cannot be distinguished reliably from timestamps alone.

Exclude unmarked calibration status records from selecting the playback origin and duration, while retaining their metadata. Choose the earliest unwrapped timed sample as playback zero. For raw EKF replay, deliver GPS velocity before IMU on equal timestamps. The existing Python raw replay rejects backwards time within the same source stream and ignores duplicate source timestamps, then sorts GPS/IMU by time. Android and Windows replay show the latest sample at or before the playback timestamp, with staleness limits of 2 seconds for attitude and position and 1 second for engine and vehicle snapshots.

### 3.2 Event marker bit

The marker is bit 7 of the record tag. It has no additional payload bytes, event ID, event description or marker record type. Any of the seven kinds can carry this flag.

When the user requests **Mark event**, the writers mark the next 100 ms of *device time*, starting with the next recorded telemetry sample. For an event anchored at unwrapped time `t`, records are marked when their timestamps are in the half-open interval `[t, t + 100 ms)`. Overlapping requests extend or merge the interval; multiple requests before the next sample coalesce through a pending flag. Already-written records are not modified. A snapshot of mounting calibration prepended at recording start is unmarked and does not anchor the marker clock.

To keep exact marker information, expose `marked` per record. To display marker events, sort marked sample times and group them into events. The mobile and Windows replay timelines start a new event when consecutive marked samples are at least 100 ms apart or an unmarked sample lies strictly between them. The file encodes the marked samples themselves; an exact number or time of user button presses cannot always be reconstructed.

### 3.3 Sample cadence and file size

| Kind | Nominal stock publication cadence |
| --- | --- |
| IMU `0x02` | 100 Hz BLE publication, 200 Hz onboard acquisition |
| GPS position `0x03` | Up to 10 Hz |
| Attitude `0x04` | 100 Hz BLE publication |
| GPS velocity `0x05` | Up to 10 Hz |
| Mounting calibration `0x06` | On state changes, plus initial snapshot when available |
| Engine `0x08` | Up to 60 Hz, new readings and validity transitions |
| Vehicle snapshot `0x0C` | Up to 20 Hz, including validity transitions |

The sensor publication and GNSS rates can be changed in menuconfig. BLE queues hold the latest values and notification delivery may be irregular. Use timestamps and validity information to identify gaps. The file format imposes no mandatory sample frequency, ordering, or record count for any given kind.

At the nominal rates with all ordinary telemetry streams active, the raw payload plus tag traffic is approximately 3000 bytes/s (10.8 MB per hour, excluding the header and occasional calibration packets). **BLE test** with only IMU and the two GPS streams is approximately 1440 bytes/s (5.18 MB per hour). Actual file sizes depend on delivered samples.

## 4. Writer and reader interoperability

### Writer requirements

1. Open a new binary file and write the eight-byte header exactly once.
2. For every recorded packet, validate its type and payload length against the v1 registry.
3. Write one tag byte, including the marker bit if applicable, followed immediately by the original payload bytes. If generating records from decoded values, use the little-endian field types, integer units and validity rules above.
4. Preserve order and actual timestamps, including invalid samples and calibration status. Flush periodically and close the stream after recording.
5. Append no footer. A capture from a fresh device boot needs a separate file.

Android flushes its binary stream every 60 appended rows and Windows flushes approximately every 500 ms. A crash or interrupted export can leave an incomplete final record. The production readers accept all complete records before a truncated final payload, with a partial-capture indication or warning. A wrong header or unknown kind is an error. Because there is no checksum or record-length field, a damaged byte can corrupt alignment and some corruption may be undetectable.

### Recording contexts and available data

| Context | Recorded content |
| --- | --- |
| **TRACE Core** (`TRACE-Core`) | `.mlog` with IMU, position, GPS velocity, lean, mounting calibration, engine and extended vehicle snapshot when delivered |
| **BLE test** (`TRACE-BLE`) | `.mlog` with raw IMU and the two GPS streams. Optional raw CAN frames are exported to a separate `-gvret.csv`. |
| **Simulator** | Telemetry CSV, rather than a binary capture |

The v1 format does not store raw CAN frames (`0x07`), gyro CRT status (`0x09`), battery voltage (`0x0A`) or FOC status (`0x0B`). Those are separate live BLE characteristics. It also has no fields for wheelie count/peak/duration/distance, odometer, fuel level, firmware configuration, sensor range, full estimator state, or vehicle identity. Wheelies can be inferred or recomputed using the recorded attitude or raw input. Older v1 files may omit the later-added engine and vehicle records; readers should accept any subset of the seven known kinds.

### Compatibility and replay

- Raw EKF recomputation requires at least one `0x02` IMU record and one `0x05` GPS velocity record, an initial quiet segment and the correct sensor scaling/mount transform. The production EKF receives higher-rate raw IMU updates than the BLE recorder, so offline recomputation may differ from the saved onboard estimate.
- Extracting the onboard attitude requires `0x04` records. Aiding 0 means no valid roll/pitch estimate.
- The Android and Windows visual replay readers require at least one attitude or position record. They accept older recordings without engine or extended CAN packets.
- Live telemetry adapters can synthesize snapshots for new recordings using the exact payload definitions above. Unavailable data should be represented through the validity fields rather than invented values.

The on-disk format version remains 1 even though later v1 writers added engine and vehicle record tags. If implementing future extensions, coordinate the record registry/version with every reader because v1 has no independently encoded record length.

## 5. Portable reference implementation (Python 3)

The following standard-library-only implementation reads and writes complete v1 files while preserving all raw values and marker flags. It is usable independently of the repository.

```python
import struct
import warnings

HEADER = b"MT07LOG\x01"
LAYOUTS = {
    0x02: struct.Struct("<I6h"),
    0x03: struct.Struct("<IiiiHBB"),
    0x04: struct.Struct("<IhhB"),
    0x05: struct.Struct("<IIiiI"),
    0x06: struct.Struct("<IhhhB"),
    0x08: struct.Struct("<IHBB"),
    0x0C: struct.Struct("<IH5B4HB"),
}

def read_mt07(path, *, allow_partial=True):
    """Yield (kind, marked, fields), with timestamp in fields[0]."""
    with open(path, "rb") as f:
        if f.read(8) != HEADER:
            raise ValueError("Invalid MT07LOG magic or unsupported version")
        while True:
            offset = f.tell()
            tag = f.read(1)
            if not tag:
                break
            kind = tag[0] & 0x7F
            marked = bool(tag[0] & 0x80)
            if kind not in LAYOUTS:
                raise ValueError(f"Unknown MT07 record {kind:#04x} at {offset}")
            layout = LAYOUTS[kind]
            payload = f.read(layout.size)
            if len(payload) != layout.size:
                message = f"Incomplete final record at byte {offset}"
                if not allow_partial:
                    raise ValueError(message)
                warnings.warn(message)
                break
            yield kind, marked, layout.unpack(payload)

def write_mt07(path, records):
    """Write iterable of (kind, marked, fields) tuples."""
    with open(path, "xb") as f:
        f.write(HEADER)
        for kind, marked, fields in records:
            if kind not in LAYOUTS:
                raise ValueError(f"Unsupported MT07 record kind {kind:#04x}")
            payload = LAYOUTS[kind].pack(*fields)
            f.write(bytes([kind | (0x80 if marked else 0)]))
            f.write(payload)

def timeline(records):
    """Unwrap/reorder timed records; keep unmarked calibration as metadata separately."""
    latest_stamp = None
    latest_time = 0
    timed = []
    for kind, marked, fields in records:
        if kind == 0x06 and not marked:
            continue
        stamp = fields[0]
        if latest_stamp is None:
            latest_stamp = stamp
        delta = ((stamp - latest_stamp + 0x80000000) & 0xFFFFFFFF) - 0x80000000
        time = latest_time + delta
        if delta > 0:
            latest_stamp, latest_time = stamp, time
        timed.append((time, kind, marked, fields))
    timed.sort(key=lambda item: item[0])
    if timed:
        origin = timed[0][0]
        return [(t - origin, k, m, fields) for t, k, m, fields in timed]
    return []
```

An implementation can use the unpacked fields directly for processing or repack them with the same layout to preserve bytes exactly. The reference `timeline` function is for presentation; the raw file order and all metadata remain available from `read_mt07`.

## 6. Byte-for-byte interoperability fixture

This complete 119-byte synthetic v1 recording contains every supported kind and the historical brake validity bit to demonstrate compatibility. The mounting-status snapshot has timestamp 900 ms and is unmarked. All other records are at 1000 ms and marked as one event. The line breaks below are for readability and are not file bytes.

```text
4D 54 30 37 4C 4F 47 01
06 84 03 00 00 90 01 A8 FD 50 46 00
82 E8 03 00 00 00 00 00 00 00 F0 00 00 00 00 00 00
83 E8 03 00 00 87 0E AF 1C 07 4E A1 06 80 1A 06 00 C4 09 83 0A
84 E8 03 00 00 80 0C 06 FF 03
85 E8 03 00 00 40 E2 01 80 98 3A 00 00 20 4E 00 00 78 00 00 00
88 E8 03 00 00 70 17 03 01
8C E8 03 00 00 FF 07 13 61 14 C0 58 2E 22 FC 21 DC 3D 83 04 48
```

Expected decoded values:

| Kind | Expected result |
| --- | --- |
| `0x06` | 900 ms, unmarked, mounting roll +4°, pitch −6°, yaw +180°, state Idle |
| `0x02` | 1000 ms, marked, acceleration counts `(0, 0, -4096)`, gyro counts `(0, 0, 0)` |
| `0x03` | 1000 ms, marked, 48.1234567° N, 11.1234567° E, 400 m MSL, 90 km/h, valid fix type 3, 10 satellites |
| `0x04` | 1000 ms, marked, roll +32°, pitch −2.5°, GPS aided (3) |
| `0x05` | 1000 ms, marked, GPS epoch 123456 ms, north 15 m/s, east 20 m/s, speed accuracy 0.12 m/s, valid |
| `0x08` | 1000 ms, marked, 6000 RPM, gear 3, valid |
| `0x0C` | 1000 ms, marked, mask `0x07FF`, ECU gear 3, TCS 2, PWR 2, dash PWR 1, starter off, first start on, historical brake flag on (virtual brake unavailable), neutral off, 20 rear pulses, coolant 90°C, air 25°C, rear speed 87.5 km/h, front speed 87 km/h, APS 50%, TPS raw 1155, commanded TPS raw 72 |

Create an actual fixture by writing `bytes.fromhex(...)` with the hexadecimal block above to a binary `.mlog` file. A correct reader returns seven records in the stated order, with exactly six marked packets. Re-encoding the returned raw fields with `write_mt07` reproduces the original 119 bytes. The presentation timeline starts at 0 ms for all six timed samples; the calibration metadata does not create a 100 ms lead-in.

Recommended additional implementation checks:

- Reject a header with a version other than `0x01` or a tag not in the v1 registry.
- Truncate the fixture's last byte. The partial reader should return six complete records and report an incomplete final one.
- Verify signed negative accelerometer, gyro, angle and coordinate fields.
- Test an uptime wrap from `0xFFFFFFCD` to `0x0000001E`, which represents an 81 ms increase.
- Set the `0x03` position-valid or `0x05` GPS-valid bit to zero and ensure the data is treated as unavailable for its intended use.
- Set the `0x08` engine validity to zero with RPM zero and gear 255; verify gear is unavailable.
- Clear individual `0x0C` validity bits while leaving nonzero fields; verify only the corresponding values expire.
- Test files containing only the older sensor/attitude tags and files without calibration or markers.

## 7. Repository implementation references

| Responsibility | Source |
| --- | --- |
| Android writer and marker interval | [CaptureFile.java](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/CaptureFile.java) · [CaptureMarker.java](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/CaptureMarker.java) · [CaptureService.java](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/CaptureService.java) |
| Android decoder and replay | [Telemetry.java](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/Telemetry.java) · [ReplayLog.java](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/ReplayLog.java) |
| Windows writer, decoder and replay | [Capture.cs](../trace_tools/trace_connect_windows/Capture.cs) · [Protocol.cs](../trace_tools/trace_connect_windows/Protocol.cs) · [ReplayLog.cs](../trace_tools/trace_connect_windows/ReplayLog.cs) |
| Firmware payload serializations | [telemetry_payload.c](../components/ble_telemetry/telemetry_payload.c) · [ble_telemetry.c](../components/ble_telemetry/ble_telemetry.c) |
| CAN field decoding and freshness | [vehicle_can_decode.c](../trace_core/main/vehicle_can_decode.c) · [vehicle_telemetry.h](../components/ble_telemetry/include/vehicle_telemetry.h) |
| Desktop EKF record reader | [replay_lean_ekf.py](../trace_tools/sim_tools/replay_lean_ekf/replay_lean_ekf.py) |
| Dashboard binary adaptation and sample generation | [replay_dashboard_data.py](../trace_tools/sim_tools/replay_dashboard/replay_dashboard_data.py) |

[BLE wire protocol](BLE-Telemetry.md) · [Recording workflow](Android-and-Windows.md) · [Replay and simulation](Replay-and-Simulation.md) · [Wiki home](Home.md)
