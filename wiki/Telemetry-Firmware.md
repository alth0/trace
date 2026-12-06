# Telemetry firmware

The `firmware_mt07_telmod` application runs the BMI270 and FOXEER
M10Q-250, estimates motorcycle roll and pitch, and publishes **MT07-LEAN**
over BLE. Use it for logging and controlled tests. Vehicle control and
safety systems must remain independent of the estimate.

## Set up the board

From `firmware_mt07_telmod`, follow [Build and flash](Getting-Started.md#build-and-flash).
In **MT-07 hardware tests** in `menuconfig`, confirm the GPS UART
assignment. In **MT-07 IMU mounting**, set the rotation from the sensor
axes to the motorcycle axes.

At the zero mounting angles, BMI270 **+X points forward, +Y points right,
and +Z points down**. The transform applies X, then Y, then Z rotations.
On the bench, check the sign by tilting right, then check zero with the
motorcycle upright on level ground.

Attach the antenna and keep the assembly still at startup until the BMI270
completes its component retrim and motion streaming starts. The BMI270 keeps
the resulting gyro gain in sensor RAM. In nRF Connect, connect to **MT07-LEAN** and subscribe to
`783b0004` for roll, pitch, and aiding status. Subscribe to `783b0002` and
`783b0003` for raw IMU and GPS position. See the [packet formats](BLE-Telemetry.md#gatt-characteristics).
Use [MT07-BLE](BLE-Telemetry.md#connect-to-the-ble-test) to record raw EKF
inputs with the Android recorder.

## Calibrate the mounting with FUNC

Hold the motorcycle upright and level. Press and release **FUNC** and keep
it still while **STAT** is on. The firmware averages two seconds of quiet
IMU data and checks for movement and sample gaps. It uses gravity to
calculate roll and pitch, with yaw taken from **MT-07 IMU mounting**.

The firmware saves a successful roll and pitch calibration in ESP32 NVS
and restores it at boot. It uses the `menuconfig` roll and pitch if there
is no valid saved pair. Yaw always comes from `menuconfig`. STAT turns off
when the EKF has reinitialized or when calibration is rejected. Check the
serial console for the result and the exact `--mount ROLL PITCH YAW` option
for desktop replay. **Calibrate mounting** in the Android app follows the
same procedure.

## How the EKF works

1. A quiet interval of at least 500 ms establishes tilt and initial X/Y
   gyro biases. The state contains roll, pitch, and those two biases.
2. The IMU drives prediction. Bias-corrected body gyro rates enter the full
   Euler roll and pitch equations, including coupling with body yaw.
3. Consecutive GPS north/east velocities estimate forward acceleration
   from 4.0 m/s upward. The current gyro heading rate times GPS speed gives
   the lateral acceleration. The filter combines those terms with gravity
   to predict the accelerometer reading and blends toward an average
   when vibration makes the instantaneous reading unreliable.
4. Above 0.16 rad/s of absolute roll rate, the filter suspends GPS aiding
   for 450 ms after the last sample above the threshold. After a hold with
   usable GPS throughout, variance drops from 4 times normal to normal over
   100 ms. Missing or unusable GPS acceleration instead triggers the
   350 ms ramp from 16 times normal. With GPS unavailable, steady straight-line
   gravity correction can resume during the hold once roll rate settles below
   0.06 rad/s.

The firmware uses single-precision C math. The two gyro bias process noise
densities are each `2e-5`. During gyro-only prediction, the bias estimates
stay fixed while their covariance propagates. The
[math guide](../firmware_mt07_telmod/lean_ekf.md) derives the prediction and
measurement equations and includes a worked turn.

## Aiding and limitations

| Code | Meaning |
| ---: | --- |
| 0 | Waiting to initialize. The BLE packet contains zero angles and the replay CSV leaves them blank. |
| 1 | Gyro-only prediction |
| 2 | Gravity correction during initialization, quiet conditions, or steady straight-line motion |
| 3 | Accelerometer correction using GPS-derived forward acceleration and gyro-derived lateral acceleration |

GPS input requires a valid position and receiver-estimated speed accuracy
at most 500 mm/s. Differentiation requires consecutive velocity samples
and sufficient speed. GPS aiding can be lost when data goes stale or
when the magnitude of the measured acceleration differs too far from
the expected value.

Course over ground approximates the motorcycle's heading. Slip, poor GPS,
bumps, and high pitch can degrade or suspend the estimate. Gyro-only
estimates can drift. An IMU gap over 100 ms or pitch outside ±75° requires
reinitialization. Verify mounting and accuracy on real data before using
the estimates for analysis.

The production C filter is in
[lean_ekf.c](../firmware_mt07_telmod/main/lean_ekf.c). The build uses sensor
drivers from the hardware test and the BLE transport from the BLE test.
The [desktop tools](Replay-and-Simulation.md) reuse the same filter.
