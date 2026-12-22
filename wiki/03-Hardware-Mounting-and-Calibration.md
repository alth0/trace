# 03 · Hardware mounting and calibration

The mounting tare establishes the relationship between the BMI270 and the motorcycle. BMI270 component re-trimming (CRT) calibrates the sensor's gyro gain. Fast offset compensation (FOC) calibrates accelerometer and gyro zero offsets. The EKF also estimates gyro biases while running. [System architecture](01-System-Architecture.md)

## Under-seat installation on an MT-07

1. **Bring up the board on a bench.** Use USB-C power. Flash the hardware test and verify the IMU and the GPS UART before connecting the vehicle harness. For BLE or Wi-Fi, attach the external ESP32-S3 antenna. [Hardware test](Hardware-Test.md) · [Connector pinout](Hardware.md)
2. **Choose a rigid mounting point.** Start with a location under the seat that lets the board stay fixed relative to the chassis. Secure the enclosure and strain-relieve cables. Check seat clearance and connector access before tightening the mount. The PCB layout shows the mounting holes. Hole locations on the motorcycle and a vehicle-side harness drawing are outside the KiCad design. [PCB layout](../kicad_mt07_telmod/mt07-esp32s3-telmod.kicad_pcb)
3. **Align the axes.** The filter expects body +X forward, +Y right and +Z down. Identify the installed BMI270 axes from the part orientation and PCB layout. Set the sensor-to-motorcycle yaw in **IMU & Sensor Acquisition** under `idf.py menuconfig`. The configured roll and pitch are used as fallback tilt. Gravity can determine the mount's tilt but gives no heading reference for yaw. [Mounting options](Menuconfig.md) · [Frame transform](../firmware_mt07_telmod/main/lean_imu_frame.h)
4. **Route the antennas and check the wiring.** Keep the GPS receiver positioned for sky view and check that UART1 pin order and baud match the wiring. Use a valid position and a stable speed reading to confirm reception before calibrating. [GPS bench check](Hardware-Test.md#gps-test)
5. **Flash the telemetry firmware and calibrate.** Perform CRT followed by FOC with the module physically level and stationary, before permanently installing it at a tilt. Then hold the motorcycle upright on level ground with the engine off and perform mounting tare in the installed orientation. A tilted side-stand pose becomes part of the measured mounting offset. [Build and flash](Getting-Started.md#build-and-flash)

## BMI270 component re-trimming

In `firmware_mt07_telmod`, connect in either companion app's **Telemetry module** context and select **Calibrate gyro (CRT)**. Park the motorcycle with the engine switched off. The IMU task checks stationary acceleration and gyro data before starting the blocking CRT. Keep it still until the app reports the result. Perform CRT before FOC. A successful new CRT clears any previous FOC offsets.

`bmi270_calibrate_gyro()` resets and initializes the device, disables advanced power saving, enables gyro gain compensation and calls `bmi2_do_crt()`. After success it reads the three sensitivity trim registers at `0x78–0x7A`, verifies that they can be restored after reset, and returns them for a commit to the ESP32's NVS. On the next boot the driver reloads the saved registers and enables gyro gain compensation before sampling. Failed retrim attempts resume sampling with the previous trim. [Shared BMI270 driver](../components/bmi270_imu/bmi270_imu.c) · [ESP32 trim storage](../firmware_mt07_telmod/main/gyro_trim_storage.c)

In `hwtest_mt07_telmod` and `bletest_mt07_telmod`, the configurable boot CRT still runs when the IMU stream starts. Those test projects use volatile retrim results for their current session. [Bosch guidance on restoring sensitivity trim](https://community.bosch-sensortec.com/mems-sensors-forum-jrmujtaw/post/bmi270-motionless-sens-error-compensation-re-trimming-crt---new-8mzpgIA1RZ6Q7ga)

## BMI270 fast offset compensation

1. Complete CRT and wait for confirmation that the sensitivity trim was saved.
2. With the engine off, place the module on a truly level, stationary surface. Use a physical level to verify the sensor's Z axis is vertical. Both Z-up and Z-down orientations are supported. An upright motorcycle alone may still leave the mounted sensor tilted.
3. In the Android or Windows **Telemetry module** context, select **Calibrate accel and gyro (FOC)**. Keep the module completely still until the result is reported.
4. The firmware checks stationarity and raw sensor level (approximately 2° maximum tilt), then calls `bmi2_perform_accel_foc()` and `bmi2_perform_gyro_foc()` with the saved CRT applied. It checks the samples during FOC and verifies restored compensated readings before committing the offsets.
5. After installing the module, perform the mounting tare with the motorcycle upright. CRT and FOC correct sensor gain and offsets; mounting tare establishes the body frame.

The firmware stores the CRT gain and optional FOC registers together in ESP32 NVS, namespace `gyro_trim`, key `calibration_v2`. It can load a previously saved CRT-only `gain_v1` record. On startup it restores the gain and FOC offsets into the BMI270's volatile registers and enables compensation. Failed calibrations retain the previous saved record. A successful new CRT removes the FOC offsets and requires a new FOC.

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
| BMI270 CRT gain and FOC offsets | In telemetry firmware, an atomic record in ESP32 NVS, namespace `gyro_trim`, key `calibration_v2` (legacy CRT-only `gain_v1` is read on migration). The driver restores the volatile gain and enabled offset registers at startup. |
| EKF gyro biases | In the estimator state in ESP32 RAM. |

A motion rejection or a storage error keeps the previous running calibration. A saved tare takes precedence over menuconfig roll and pitch. Re-tare after moving the board. The firmware logs the applied angles in `--mount ROLL PITCH YAW` order for desktop replay. [Calibration integration](../firmware_mt07_telmod/main/main.c) · [NVS storage](../firmware_mt07_telmod/main/lean_mount_storage.c) · [Replay](Replay-and-Simulation.md)

[Previous · Sensor fusion and EKF](02-Sensor-Fusion-and-EKF.md) · [Next · Simulation and validation](04-Simulation-and-Validation.md)
