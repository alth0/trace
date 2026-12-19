# 03 · Hardware mounting and calibration

The mounting tare establishes the relationship between the BMI270 and the motorcycle. BMI270 component re-trimming (CRT) calibrates the sensor's gyro gain. The EKF also estimates gyro biases while running. These three adjustments happen at different points in the pipeline. [System architecture](01-System-Architecture.md)

## Under-seat installation on an MT-07

1. **Bring up the board on a bench.** Use USB-C power. Flash the hardware test and verify the IMU and the GPS UART before connecting the vehicle harness. For BLE or Wi-Fi, attach the external ESP32-S3 antenna. [Hardware test](Hardware-Test.md) · [Connector pinout](Hardware.md)
2. **Choose a rigid mounting point.** Start with a location under the seat that lets the board stay fixed relative to the chassis. Secure the enclosure and strain-relieve cables. Check seat clearance and connector access before tightening the mount. The PCB layout shows the mounting holes. Hole locations on the motorcycle and a vehicle-side harness drawing are outside the KiCad design. [PCB layout](../kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pcb)
3. **Align the axes.** The filter expects body +X forward, +Y right and +Z down. Identify the installed BMI270 axes from the part orientation and PCB layout. Set the sensor-to-motorcycle yaw in **IMU & Sensor Acquisition** under `idf.py menuconfig`. The configured roll and pitch are used as fallback tilt. Gravity can determine the mount's tilt but gives no heading reference for yaw. [Mounting options](Menuconfig.md) · [Frame transform](../firmware_mt07_telmod/main/lean_imu_frame.h)
4. **Route the antennas and check the wiring.** Keep the GPS receiver positioned for sky view and check that UART1 pin order and baud match the wiring. Use a valid position and a stable speed reading to confirm reception before calibrating. [GPS bench check](Hardware-Test.md#gps-test)
5. **Flash the telemetry firmware and calibrate in the installed orientation.** Rest the motorcycle upright on level ground with the engine off. Perform gyro retrim and mounting tare using the procedures below. A tilted side-stand pose becomes part of the measured mounting offset. [Build and flash](Getting-Started.md#build-and-flash)

## BMI270 component re-trimming

In `firmware_mt07_telmod`, connect in the Android app's **Telemetry module** context and tap **Calibrate gyro (CRT)**. Park the motorcycle with the engine switched off. The IMU task checks stationary acceleration and gyro data using the mounting-tare motion limits before starting the blocking CRT. Keep it still until the app reports the result.

`bmi270_calibrate_gyro()` resets and initializes the device, disables advanced power saving, enables gyro gain compensation and calls `bmi2_do_crt()`. After success it reads the three sensitivity trim registers at `0x78–0x7A`, verifies that they can be restored after reset, and returns them for a commit to the ESP32's NVS. On the next boot the driver reloads the saved registers and enables gyro gain compensation before sampling. Failed retrim attempts resume sampling with the previous trim. [Shared BMI270 driver](../components/bmi270_imu/bmi270_imu.c) · [ESP32 trim storage](../firmware_mt07_telmod/main/gyro_trim_storage.c)

In `hwtest_mt07_telmod` and `bletest_mt07_telmod`, the configurable boot CRT still runs when the IMU stream starts. Those test projects use volatile retrim results for their current session. [Bosch guidance on restoring sensitivity trim](https://community.bosch-sensortec.com/mems-sensors-forum-jrmujtaw/post/bmi270-motionless-sens-error-compensation-re-trimming-crt---new-8mzpgIA1RZ6Q7ga)

## Perform and verify mounting tare

1. Wait for IMU sampling. Hold the motorcycle upright and stationary on level ground.
2. Press and release **FUNC** on the telemetry firmware. In Android, select **Telemetry module**, connect to `MT07-LEAN`, tap **Calibrate mounting**, and confirm. Both send the same calibration request to the IMU task. The local trigger uses the 30 ms debounced release.
3. Keep the motorcycle still while **STAT** is on. The code waits 250 ms, then collects 2,000 ms of accepted raw accelerometer samples. During that interval the GPS moving latch must stay clear, the acceleration norm must differ from 1 g by less than 0.5 m/s², the gyro norm must stay below 0.08 rad/s, and the acceleration vector must stay within 0.35 m/s² of the first accepted sample. A gap above 100 ms between accepted samples rejects the attempt.
4. After the save, keep the motorcycle still for EKF reinitialization. Check the Android **Calibration complete** status or verify the serial save message and the return of a valid lean estimate. STAT goes off when the filter is ready or when calibration is rejected. Check the applied angles and verify a near-zero roll and pitch with the motorcycle upright and level. If a valid moving GPS fix was lost, wait for a fresh accepted stationary update to clear the moving latch.
5. Reboot without moving the installed board. Verify **Restored mount calibration** on the serial console and compare the reported offsets with the saved pair.

`lean_mount_calibration_sample()` calculates tilt from the mean specific-force vector in sensor axes. With the angle units converted to degrees, `lean_mount_rotation()` builds `Rz(yaw) * Ry(pitch) * Rx(roll)`, and `lean_imu_to_body()` applies it to accelerometer and gyro data. The saved values are the sensor-to-motorcycle correction angles. [Tare implementation](../firmware_mt07_telmod/main/lean_mount_calibration.c) · [Frame transform](../firmware_mt07_telmod/main/lean_imu_frame.h)

### Persistence and failure behavior

| Value | Storage and lifetime |
| --- | --- |
| Mounting roll and pitch | Signed centidegrees in ESP32 NVS, namespace `lean_mount`, key `tilt_v1`. The same pair is reused without a flash write, and a changed pair is committed before the running transform is updated. |
| Mounting yaw | `CONFIG_MT07_IMU_MOUNT_YAW_DEG` in the firmware build. |
| Fallback roll and pitch | `CONFIG_MT07_IMU_MOUNT_ROLL_DEG` and `CONFIG_MT07_IMU_MOUNT_PITCH_DEG`, used on a missing or invalid saved tilt. |
| BMI270 CRT gain | In telemetry firmware, three seven-bit sensitivity trim values in ESP32 NVS, namespace `gyro_trim`, key `gain_v1`. The driver restores the BMI270's volatile gain registers at startup. |
| EKF gyro biases | In the estimator state in ESP32 RAM. |

A motion rejection or a storage error keeps the previous running calibration. A saved tare takes precedence over menuconfig roll and pitch. Re-tare after moving the board. The firmware logs the applied angles in `--mount ROLL PITCH YAW` order for desktop replay. [Calibration integration](../firmware_mt07_telmod/main/main.c) · [NVS storage](../firmware_mt07_telmod/main/lean_mount_storage.c) · [Replay](Replay-and-Simulation.md)

[Previous · Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md) · [Next · Simulation and validation](04-Simulation-and-Validation.md)
