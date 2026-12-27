# 01 · System architecture

TRACE targets the 2025 Yamaha MT-07 vehicle electrical and CAN architecture. The Core CAN decoder interprets eight specific standard identifiers; other vehicles require their own verified CAN mappings and electrical integration. The estimator also requires the installation-specific IMU orientation and tare.

`trace_core` runs the live estimator on the ESP32-S3. The GPS and IMU tasks receive measurements independently. The EKF runs in the IMU callback and Android handles recording. [Firmware entry point](../trace_core/main/main.c)

```mermaid
flowchart LR
    BMI["BMI270 · SPI2"] --> Init["Restore gyro gain from ESP32 NVS"]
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
    BLE --> Android["Android · gauges, GPS trail, .mlog"]
    Android --> Replay["Desktop EKF replay and HTML report"]
```

## From sensors to estimates

| Stage | Implementation |
| --- | --- |
| BMI270 start and digital filtering | `initialize_imu()` restores saved CRT gain and FOC offsets from ESP32 NVS before streaming. Both companion apps provide separate CRT and FOC controls. Both sensors run at 100 Hz ODR. The accelerometer uses `BMI2_ACC_NORMAL_AVG4` at ±8 g and the gyro uses `BMI2_GYR_OSR4_MODE` at ±1000 °/s. The driver uses SPI2, mode 0, at 1 MHz and polls for both data-ready flags. [BMI270 driver](../components/bmi270_imu/bmi270_imu.c) |
| Mounting correction | `restore_mount()` loads roll and pitch from ESP32 NVS at startup, with configured defaults as fallback. `lean_imu_to_body()` scales the raw counts and applies the same sensor-to-motorcycle rotation to acceleration and angular rate. [Main task](../trace_core/main/main.c) · [Frame transform](../trace_core/main/lean_imu_frame.h) |
| GPS input | `gps_stream_samples()` requests periodic `UBX-NAV-PVT` with a 92-byte payload over UART1, with a 100 ms measurement period, one navigation solution per measurement and NMEA output disabled on that port. The telemetry firmware probes 230400, 38400, 115200 and 9600 baud, then verifies communication at 230400. It requests the Automotive model, NAV-PVT at 10 Hz and NAV-SAT at 2 Hz (every fifth navigation solution) with an acknowledged `UBX-CFG-VALSET` to receiver RAM and battery-backed RAM (BBR). NAV-SAT frames are checksum-checked and skipped by the application. The driver checks the UBX checksum and timestamps reception in device uptime. It also exposes the receiver's GPS time of week. [UBX driver](../components/gps_ubx/gps_ubx.c) |
| Task handoff | `on_gps()` overwrites a one-entry GPS queue. `on_imu()` consumes a pending GPS sample, supplies its north/east velocity to `lean_ekf_gps()`, updates mounting calibration, then calls `lean_ekf_update()`. This task owns the filter state. [Main task](../trace_core/main/main.c) |
| BLE publication | NimBLE hosts the GATT service. An ESP timer schedules publish work on the host. A 16,667 µs tick makes IMU and lean notifications nominally 60 Hz. GPS position and replay data arrive at up to 10 Hz. The service publishes the latest queued sensor sample, so BLE records can miss updates used by the live filter. [NimBLE service](../components/ble_telemetry/ble_telemetry.c) · [Packet reference](BLE-Telemetry.md) |

The EKF applies a separate correction-only acceleration average when vibration warrants it. See [Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md#accelerometer-correction). For CRT and NVS behavior, see [Hardware mounting and calibration](03-Hardware-Mounting-and-Calibration.md).

## Application boundaries

Each ESP-IDF project builds a separate image. Its top-level CMake file registers the repository's `components/` directory through `EXTRA_COMPONENT_DIRS`. The app's `main` component declares what it uses with `PRIV_REQUIRES`.

| Component | Responsibility |
| --- | --- |
| `bmi270_imu` | SPI wiring, Bosch BMI270 dependency, CRT and raw motion sampling. [Component](../components/bmi270_imu) |
| `gps_ubx` | UART pin selection, UBX boot and receive logic, and shared GPS Kconfig options. [Component](../components/gps_ubx) |
| `ble_telemetry` | NimBLE service and packet encoders. Bletest supplies callbacks for its optional CAN characteristic. [Component](../components/ble_telemetry) |
| `can_twai` | Board GPIO assignments and TWAI node creation. Each app handles its own traffic. [Component](../components/can_twai) |
| `trace_config` | Shared project menu, ESP32-S3 board mapping, and FUNC/STAT helpers. [Menuconfig](Menuconfig.md) |

| Image or host | Data path |
| --- | --- |
| `trace_hwtest` | Physical bench checks and FUNC-selected IMU CSV or UBX polling on the serial console. [Hardware test](Hardware-Test.md) |
| `trace_bletest` | Raw sensor GATT notifications. Optional TWAI listen-only CAN feed goes to Android as a separate GVRET Native CSV. [BLE telemetry](BLE-Telemetry.md) |
| `trace_core` | Raw and estimated GATT values, with FUNC or BLE mounting calibration. [Telemetry firmware](Telemetry-Firmware.md) |
| `trace_gvret` | TWAI ↔ GVRET binary stream over native USB Serial/JTAG or Wi-Fi TCP. [GVRET bridge](GVRET-Bridge.md) |
| `trace_tools/trace_lab_hil` | Second ESP32-S3 board generates CAN traffic on a bench, controlled over USB serial with BLE validation in its Windows companion. [HiL simulator](../trace_tools/trace_lab_hil/README.md) |
| Android and Windows | Android records the board's BLE payloads to `.mlog`. The Windows simulator advertises its own GATT service for the Android CSV workflow. [Android and Windows](Android-and-Windows.md) |
| Native tools | The synthetic simulator and sensor-log replay compile the same EKF C source as the firmware. [Simulation and validation](04-Simulation-and-Validation.md) · [Replay](Replay-and-Simulation.md) |

[Home](Home.md) · [Next · Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md)
