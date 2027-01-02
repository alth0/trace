# Telemetry firmware

The production firmware decodes CAN signals from the 2025 Yamaha MT-07. RPM, gear, wheel speed, throttle and temperature scaling are specific to those message layouts. The hardware and mounting configuration must be validated on the target vehicle.

`trace_core` runs the live roll and pitch estimator and advertises as **TRACE-Core**. For the sensor paths and scheduling, see [System architecture](01-System-Architecture.md).

## Set up the board

1. Follow [Build and flash](Getting-Started.md#build-and-flash) in `trace_core`.
2. Attach the external antenna and match the GPS UART pin order. The firmware detects common receiver baud rates and switches to 230400 baud. Set the IMU mounting yaw in **IMU & Sensor Acquisition**. The first boot uses the configured roll and pitch when there is no saved tare. [Hardware reference](Hardware.md) · [Menuconfig](Menuconfig.md)
3. Keep the motorcycle upright and still through sensor startup and EKF initialization. Connect in the Android **TRACE Core** context or subscribe using nRF Connect. [Android workflow](Android-and-Windows.md#record-from-the-board) · [GATT characteristics](BLE-Telemetry.md#gatt-characteristics)

## Calibrate the mounting with FUNC

Press and release the FUNC button while the motorcycle is upright and still on level ground. Keep it still while the STAT LED is on. The firmware saves the measured roll and pitch to ESP32 NVS and reinitializes the EKF. The **Calibrate mounting** action in Connect on Android or Windows runs the same procedure. [Calibration instructions](03-Hardware-Mounting-and-Calibration.md#perform-and-verify-mounting-tare)

## How the EKF works

Core predicts roll and pitch at 200 Hz. The default firmware estimates forward acceleration by fitting a line to the last eight accepted GNSS speed measurements. Enable `CONFIG_MT07_EKF_CAN_VELOCITY_AIDING` in menuconfig to combine wheel speeds with GNSS instead. The estimator ignores the front wheel during a detected wheelie.

See the [GPS/gyro acceleration model and prediction](02-Sensor-Fusion-and-EKF.md) and the [full derivation](../trace_core/lean_ekf.md).

## Aiding and limitations

See the [gating rules](02-Sensor-Fusion-and-EKF.md#accelerometer-correction) and [aiding codes](02-Sensor-Fusion-and-EKF.md#aiding-codes). Use the [simulator](04-Simulation-and-Validation.md) for controlled comparisons and [replay](Replay-and-Simulation.md) to compare saved sensor data with onboard estimates.
