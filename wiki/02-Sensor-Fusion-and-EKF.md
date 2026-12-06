# 02 · Sensor fusion and EKF

The filter estimates two angles and two body-frame gyroscope biases. Roll is positive to the right and pitch is positive nose-up. The transform defines the motorcycle axes as forward, right and down. Angles inside the filter are in radians, gyro rates in rad/s and specific force in m/s². [Filter source](../firmware_mt07_telmod/main/lean_ekf.c) · [State and API](../firmware_mt07_telmod/main/lean_ekf.h) · [Derivation](../firmware_mt07_telmod/lean_ekf.md)

| State index | Meaning |
| --- | --- |
| `ROLL` | Roll angle |
| `PITCH` | Pitch angle |
| `BIAS_X` | Additive gyro bias about body X |
| `BIAS_Y` | Additive gyro bias about body Y |

## Prediction

`lean_ekf_update()` calls `initialize()` after 500 ms of consecutive quiet samples. Quiet means the GPS moving latch is clear, the acceleration norm is within 0.5 m/s² of standard gravity and the gyro norm is below 0.08 rad/s. Initialization takes tilt from the current gravity vector and seeds X/Y bias from the current gyro sample.

`predict()` integrates coupled 3D Euler roll and pitch rates. Subtracting bias from gyro X/Y and accounting for gyro Z prevents body-axis rotations in a banked turn from being mistaken for pure roll or pitch. The linearized process covariance adds `{0.0012f, 0.0012f, 0.00002f, 0.00002f} * dt` to the diagonal per step, where `dt` is in seconds. The bias state values stay constant during prediction and can change on an accelerometer correction through state cross-covariance. An IMU gap above 100 ms, non-finite attitude or absolute pitch above 75° invalidates the attitude and requires quiet initialization again.

## Separating gravity and cornering acceleration

An accelerometer measures specific force. During a coordinated turn the gravity and lateral acceleration contributions can produce a vector that is nearly aligned with the motorcycle's down axis, even at substantial lean. The filter predicts the full accelerometer vector using an estimate of travel acceleration. The signed lateral input is centripetal acceleration. It points into the turn, opposite to the apparent centrifugal load in the rider's frame.

1. `on_imu()` passes GPS velocity to `lean_ekf_gps()`. The firmware requires a valid position and receiver-reported speed accuracy ≤500 mm/s. The filter differences consecutive north/east velocity samples using receiver epochs, including GPS-week rollover, and projects the derivative onto the midpoint velocity direction to estimate forward acceleration. It smooths accepted updates with `dt / (0.15f + dt)` after the first valid difference.
2. With GPS aiding enabled, `lean_ekf_update()` computes rightward acceleration from GPS ground speed and the instantaneous heading rate resolved from body gyros. This avoids differentiating delayed GPS velocity to estimate the lateral component. Forward acceleration and the speed multiplier still use received GPS data.

```c
const float q = gyro[1] - filter->state[BIAS_Y];
const float yaw_rate = (sinf(roll) * q + cosf(roll) * gyro[2]) / cosf(pitch);
right = filter->speed_m_s * yaw_rate;
```

The model treats the horizontal travel direction as the forward heading and uses negligible vertical acceleration for its correction. It uses no explicit turn-radius or yaw state. Wheel slip, banked or uneven roads, coarse GPS velocity and delayed longitudinal changes can violate these assumptions.

### GPS input gates

- `recent_gps()` allows up to `GPS_MAX_AGE_MS = 500` since the last accepted reception. For a velocity difference, the epoch separation must be 50–400 ms. Duplicate epochs are ignored.
- `GPS_AID_MIN_SPEED_M_S = 4.0f` applies to both endpoint speeds and the midpoint speed. Low-speed samples can still update moving status.
- While a prior difference is valid, an inconsistent velocity step beyond `0.5 + 0.5 * 60 * dt²` m/s is discarded while retaining the last accepted fix. A derivative with horizontal magnitude above 18 m/s² invalidates the acceleration input.
- An invalid fix clears the usable velocity and acceleration flags. The moving latch (`speed >= 0.6f` on accepted velocity) retains its last value across a missing or invalid fix.

## Accelerometer correction

`correct_axis()` updates the EKF sequentially on body X, Y and Z. It compares each measured component with the predicted vector formed by rotating forward acceleration, rightward acceleration and gravity into body axes. The horizontal inputs are held fixed across the three corrections. The EKF can skip all three and continue integrating gyro rates.

```c
if (fabsf(roll_rate) > DYNAMIC_ROLL_RATE_RAD_S) {
    filter->dynamic_hold_until_ms = timestamp_ms + DYNAMIC_HOLD_MS;
    filter->dynamic_hold_active = true;
}
filter->dynamic_hold_active = filter->dynamic_hold_active &&
    (int32_t)(filter->dynamic_hold_until_ms - timestamp_ms) > 0;
```

| Condition | Effect in `lean_ekf_update()` |
| --- | --- |
| Absolute Euler roll rate > `DYNAMIC_ROLL_RATE_RAD_S` (0.16 rad/s) | Suppress GPS aiding for `DYNAMIC_HOLD_MS` (450 ms) after the latest threshold crossing. Gravity can still qualify under the rules below. |
| GPS remained usable during a roll hold | Resume with `GPS_HOLD_RECOVERY_R_SCALE` (4×) and smoothstep to 1× over `GPS_HOLD_RECOVERY_MS` (100 ms). |
| GPS was unavailable or acceleration invalid | Resume with `GPS_OUTAGE_RECOVERY_R_SCALE` (16×) and smoothstep to 1× over `GPS_OUTAGE_RECOVERY_MS` (350 ms). |
| Raw acceleration magnitude differs from expected by >5 m/s² | Skip correction and exclude the sample from the moving average. |
| Acceleration passes the raw gate | `accel_for_correction()` blends toward a 100 ms exponential average, starting at a 0.60 m/s² sample-to-average vector residual and using the full average from 1.20 m/s². The gyro prediction uses the unaveraged gyro sample. |
| GPS-aided correction | Correct when the blended acceleration magnitude differs from expected by <2.5 m/s² or the quiet check passes. Base variance is `4.0f` in (m/s²)², multiplied by the recovery scale. |
| Straight gravity correction with GPS aiding off | Requires absolute body Z gyro rate <0.06 rad/s and blended magnitude within 0.40 m/s² of 1 g. During a hold, also requires GPS to be unusable and absolute Euler roll rate <0.06 rad/s. Variance is `STRAIGHT_GRAVITY_VARIANCE` (0.16). |
| Quiet gravity correction with GPS aiding off | A quiet sample can still correct during a hold, subject to the raw magnitude gate. Variance is 0.36 if the straight gravity condition did not qualify. |

## Aiding codes

| Value | Meaning |
| --- | --- |
| 0 | Attitude uninitialized. The BLE payload carries zero angles. |
| 1 | `LEAN_GYRO_ONLY`. No accelerometer correction on this update. |
| 2 | `LEAN_GRAVITY_AIDED`. Initialization or gravity correction. |
| 3 | `LEAN_GPS_AIDED`. Accelerometer correction with the GPS/gyro horizontal acceleration estimate. |

Aiding codes describe the current output update. GPS reception may be healthy during a gyro-only interval if a gate blocks correction. The same codes appear in exported BLE captures and replay CSV output. [BLE packet reference](BLE-Telemetry.md) · [Simulation and validation](04-Simulation-and-Validation.md)

[Previous · System architecture](01-System-Architecture.md) · [Next · Hardware mounting and calibration](03-Hardware-Mounting-and-Calibration.md)
