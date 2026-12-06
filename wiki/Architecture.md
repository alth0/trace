# Architecture

The four board applications use the same hardware and are built and
flashed individually. The Android app, Windows simulator, and desktop
replay tools run independently of the board's build.

```mermaid
flowchart LR
    S["BMI270 and GPS"] --> H["Hardware test"]
    H --> U["Serial CSV and GPS logs"]
    S --> B["BLE sensor test"]
    S --> F["Telemetry firmware"]
    F --> N["MT07-LEAN BLE notifications"]
    B --> A["Android recorder"]
    W["Windows BLE simulator"] --> A
    A --> C["Capture CSV"]
    C --> R["Desktop replay"]
    R --> P["EKF CSV and HTML report"]
    CAN["Classic CAN bus"] --> G["GVRET bridge"]
    G --> SC["SavvyCAN over USB or Wi-Fi"]
```

## Shared software

| Area | How it fits |
| --- | --- |
| Sensors | [BMI270 SPI](../hwtest_mt07_telmod/main/bmi270_imu.c) and [UBX UART](../hwtest_mt07_telmod/main/gps_ubx.c) live in the hardware-test project. The BLE test and telemetry firmware build the same sensor sources. |
| BLE | [The NimBLE service](../bletest_mt07_telmod/main/ble_telemetry.c) runs in both BLE firmware builds. FreeRTOS queues hold the latest samples, and the ESP timer schedules notification work on the NimBLE host task. |
| Lean estimation | [The EKF](../firmware_mt07_telmod/main/lean_ekf.c) runs on the IMU task. The [desktop replay](../firmware_mt07_telmod/tools/replay_lean_ekf.c) builds the same filter and uses the same [sensor-frame transform](../firmware_mt07_telmod/main/lean_imu_frame.h). |
| CAN bridge | [The GVRET parser and encoder](../gvret_mt07_telmod/main/bridge.c) run over the [USB or Wi-Fi transport](../gvret_mt07_telmod/main/transport.c). A TWAI receive callback timestamps incoming frames using the ESP timer. |
| Android | [The app](../android_mt07_telmod) is a BLE central. Its foreground service collects notifications and writes a timestamped CSV. |
| Windows | [The simulator](../android_mt07_telmod/windows-simulator) advertises a separate Windows GATT service and emits the same raw sensor packet layouts. |

Use the [packet references](BLE-Telemetry.md#gatt-characteristics) and
[GVRET protocol](GVRET-Protocol.md) when writing a host client. Use the
[Doxygen reference](Documentation.md#doxygen-and-api-documentation) for
ESP-IDF function and structure details.
