# 01 · System architecture

`firmware_mt07_telmod` runs the live estimator on the ESP32-S3. The GPS and IMU tasks receive measurements independently. The EKF runs in the IMU callback and Android handles recording. [Firmware entry point](../firmware_mt07_telmod/main/main.c)

```mermaid
flowchart LR
    BMI["BMI270 · SPI2"] --> Init["Blocking CRT · volatile gyro gain"]
    Init --> Raw["100 Hz ODR · filtered raw IMU counts"]
    Raw --> Frame["Scale and rotate into bike axes"]
    Raw --> Cal["Stationary mounting tare"]
    Ctl["FUNC release or BLE request"] --> Cal
    Cal --> NVS["ESP32 NVS · roll and pitch"]
    NVS --> Frame
    Config["menuconfig · yaw and fallback tilt"] --> Frame
    GPS["u-blox M10 · UART1"] --> PVT["UBX-NAV-PVT · 10 Hz requested"]
    PVT --> Queue["Latest GPS sample"]
    Queue --> Gate["Fix and speed-accuracy check"]
    Gate --> EKF["Four-state EKF · IMU callback"]
    Frame --> EKF
    Raw --> BLE["NimBLE GATT · latest values"]
    PVT --> BLE
    Cal --> BLE
    EKF --> BLE
    BLE --> Android["Android · gauges, GPS trail, .mt07"]
    Android --> Replay["Desktop EKF replay and HTML report"]
```

## From sensors to estimates

| Stage | Implementation |
| --- | --- |
| BMI270 start and digital filtering | `initialize_imu()` runs component re-trimming (CRT) before streaming. Both sensors run at 100 Hz ODR. The accelerometer uses `BMI2_ACC_NORMAL_AVG4` at ±4 g and the gyro uses `BMI2_GYR_OSR4_MODE` at ±1000 °/s. The driver uses SPI2, mode 0, at 1 MHz and polls for both data-ready flags. [BMI270 driver](../hwtest_mt07_telmod/main/bmi270_imu.c) |
| Mounting correction | `restore_mount()` loads roll and pitch from ESP32 NVS at startup, with configured defaults as fallback. `lean_imu_to_body()` scales the raw counts and applies the same sensor-to-motorcycle rotation to acceleration and angular rate. [Main task](../firmware_mt07_telmod/main/main.c) · [Frame transform](../firmware_mt07_telmod/main/lean_imu_frame.h) |
| GPS input | `gps_stream_samples()` requests periodic `UBX-NAV-PVT` with a 92-byte payload over UART1, with a 100 ms measurement period, one navigation solution per measurement and NMEA output disabled on that port. The `UBX-CFG-VALSET` request targets receiver RAM. The driver checks the UBX checksum and timestamps reception in device uptime. It also exposes the receiver's GPS time of week. [UBX driver](../hwtest_mt07_telmod/main/gps_ubx.c) |
| Task handoff | `on_gps()` overwrites a one-entry GPS queue. `on_imu()` consumes a pending GPS sample, supplies its north/east velocity to `lean_ekf_gps()`, updates mounting calibration, then calls `lean_ekf_update()`. This task owns the filter state. [Main task](../firmware_mt07_telmod/main/main.c) |
| BLE publication | NimBLE hosts the GATT service. An ESP timer schedules publish work on the host. A 16,667 µs tick makes IMU and lean notifications nominally 60 Hz. GPS position and replay data arrive at up to 10 Hz. The service publishes the latest queued sensor sample, so BLE records can miss updates used by the live filter. [NimBLE service](../bletest_mt07_telmod/main/ble_telemetry.c) · [Packet reference](BLE-Telemetry.md) |

The EKF applies a separate correction-only acceleration average when vibration warrants it. See [Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md#accelerometer-correction). For CRT and NVS behavior, see [Hardware mounting and calibration](03-Hardware-Mounting-and-Calibration.md).

## Application boundaries

Each ESP-IDF directory builds a separate image for the same board. The hardware test owns the shared sensor drivers. The BLE sensor test and telemetry firmware both compile those drivers and share the NimBLE service and packet encoders. [Firmware build](../firmware_mt07_telmod/main/CMakeLists.txt) · [BLE test build](../bletest_mt07_telmod/main/CMakeLists.txt)

| Image or host | Data path |
| --- | --- |
| `hwtest_mt07_telmod` | Physical bench checks and FUNC-selected IMU CSV or UBX polling on the serial console. [Hardware test](Hardware-Test.md) |
| `bletest_mt07_telmod` | Raw sensor GATT notifications. Optional TWAI listen-only CAN feed goes to Android as a separate GVRET Native CSV. [BLE telemetry](BLE-Telemetry.md) |
| `firmware_mt07_telmod` | Raw and estimated GATT values, with FUNC or BLE mounting calibration. [Telemetry firmware](Telemetry-Firmware.md) |
| `gvret_mt07_telmod` | TWAI ↔ GVRET binary stream over native USB Serial/JTAG or Wi-Fi TCP. [GVRET bridge](GVRET-Bridge.md) |
| Android and Windows | Android records the board's BLE payloads to `.mt07`. The Windows simulator advertises its own GATT service for the Android CSV workflow. [Android and Windows](Android-and-Windows.md) |
| Native tools | The synthetic simulator and sensor-log replay compile the same EKF C source as the firmware. [Simulation and validation](04-Simulation-and-Validation.md) · [Replay](Replay-and-Simulation.md) |

[Home](Home.md) · [Next · Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md)
