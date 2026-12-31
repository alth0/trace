# Lean angle EKF

This page describes the equations and thresholds used by the firmware.
The filter estimates the motorcycle frame's attitude relative to gravity
and reports which correction was used for each sample.

## Frames and units

The motorcycle frame uses **forward, right, down** axes. Positive roll tips
the motorcycle right, and positive pitch raises the nose. The mounting
angles rotate both measured IMU vectors from sensor axes into motorcycle
axes. With column vectors and right-handed rotation matrices, the
mounting angles φₘ, θₘ, and ψₘ give this transform in `lean_mount_rotation()`.

$$
\mathbf v_{\mathrm{body}}
= R_z(\psi_m)\,R_y(\theta_m)\,R_x(\phi_m)\,\mathbf v_{\mathrm{sensor}}
$$

The rotations act right to left. At zero mounting angles the sensor axes
must already point forward, right, and down. The accelerometer scale is
`8 g / 32768` per count, with `g = 9.80665 m/s²`. The gyroscope scale is
`500 °/s / 32768` per count. The EKF uses radians, radians per second,
meters, and seconds. Specific force on an upright stationary
motorcycle reads approximately `[0, 0, -g]` in body coordinates.

Core samples both sensors at 200 Hz with OSR4. Prediction and adaptive
accelerometer smoothing run at the sample rate. The filter schedules one
correction every 10 ms subject to the measurement gates. BLE and MotoLog
retain the 1000 deg/s gyro scale for compatibility.

At boot the firmware restores the roll and pitch from ESP32 NVS, with
`menuconfig` angles as the fallback. The configured ψₘ always supplies the
yaw reference. To calibrate tilt, hold the motorcycle upright and level, then
press and release FUNC or tap **Calibrate mounting** in the app. After a short
settling interval, the firmware averages two seconds of stationary
accelerometer samples in sensor axes. It uses the same gravity-angle equations
as EKF initialization to calculate φₘ and θₘ. Movement or a gap over 100 ms
rejects the sample window. On success, the firmware saves the pair to NVS,
applies the rotation, and starts a fresh EKF initialization.

## State and gyro prediction

The state is roll `φ`, pitch `θ`, and the gyro biases `bₓ` and `bᵧ`
on the body X and Y axes. Let `p, q` be the body X and Y gyro rates and
`r` the body Z rate after subtracting the stationary Z offset. In
`predict()`, define `q̃ = q − bᵧ`, `k = sin(φ) q̃ + cos(φ) r`,
and `l = cos(φ) q̃ − sin(φ) r`.

$$
\begin{aligned}
\dot{\phi} &= p-b_x+\tan(\theta)\,k,\\
\dot{\theta} &= l,\\
\dot{b}_x &= 0, \qquad \dot{b}_y = 0.
\end{aligned}
$$

The filter advances the angles with a forward Euler step using the elapsed
IMU timestamp. It wraps roll to the range −π through +π. Pitch outside ±75° or an
IMU gap over 100 ms invalidates the estimate and requires reinitialization.
The stationary Z offset stays fixed between initializations. It adds no
state to the four-state covariance.

For state order `[φ, θ, bₓ, bᵧ]`, the discrete prediction Jacobian is:

$$
\begin{aligned}
F &=
\begin{bmatrix}
1+\Delta t\tan(\theta)l &
\Delta t\,k\bigl(1+\tan^2(\theta)\bigr) &
-\Delta t & -\Delta t\sin(\phi)\tan(\theta)\\
-\Delta t\,k & 1 & 0 & -\Delta t\cos(\phi)\\
0 & 0 & 1 & 0\\
0 & 0 & 0 & 1
\end{bmatrix},\\[4pt]
P^- &= FPF^{\mathsf T}
 +\Delta t\,\mathrm{diag}(0.0012,\;0.0012,\;0.00002,\;0.00002).
\end{aligned}
$$

The first two process noise densities apply to the angles and the last two
to the bias random walks. These values are tuning parameters.

## GPS acceleration

NAV-PVT provides north/east velocity and GPS time of week. Compute the
velocity derivative over successive GPS epochs, handling the week rollover.
The ESP32 receive timestamp separately checks how recently data arrived.

$$
\begin{aligned}
\mathbf v &= \begin{bmatrix}v_N & v_E\end{bmatrix}^{\mathsf T},\\
\mathbf a &= \frac{\mathbf v_k-\mathbf v_{k-1}}{\Delta t_{\mathrm{GPS}}},\\
\mathbf u &= \frac{\mathbf v_k+\mathbf v_{k-1}}{\left\lVert\mathbf v_k+\mathbf v_{k-1}\right\rVert},\\
a_f &= a_N u_N + a_E u_E,\\
a_r &= \left\lVert\mathbf v_k\right\rVert\,
       \frac{\sin(\phi)(q-b_y)+\cos(\phi)r}{\cos(\theta)}.
\end{aligned}
$$

The projected derivative above provides forward acceleration during startup.
The first usable pair seeds it directly. Later pairs use the smoothing gain
`Δt_GPS / (0.15 s + Δt_GPS)` until the speed window fills.

At 10 Hz the default window contains eight accepted fixes. For each fix,
let \(s_i\) be horizontal speed and \(t_i\) the GNSS epoch in seconds
relative to the newest fix, accounting for week rollover. The least-squares
slope replaces the startup derivative without additional smoothing.

$$
a_f = \frac{\sum_i (t_i-\bar t)(s_i-\bar s)}
           {\sum_i (t_i-\bar t)^2}.
$$

Eight equally spaced fixes span 700 ms. The slope describes acceleration
near the midpoint, about 350 ms before the latest fix. A shorter window
responds faster to changing acceleration. Set `CONFIG_MT07_EKF_GPS_SPEED_WINDOW`
to 3 through 8 for regression or 2 for the original smoothed derivative.
Rates below 10 Hz default to 2. Invalid fixes clear the history. An unusable
pair starts a new window with the current fix if it meets the speed gate.
Duplicate epochs and rejected velocity spikes leave the history unchanged.

Rightward acceleration uses the latest accepted GPS speed and the current
gyro heading rate, projected from body rates using roll and pitch. The
correction holds that value fixed across the three accelerometer axes.
The firmware accepts positions with a reported speed accuracy of at most
0.5 m/s. It ignores
duplicate GPS epochs, accepts epoch spacing from 50 to 400 ms, and uses GPS
acceleration only while the data are at most 500 ms old. Both endpoint
speeds and the midpoint speed must be at least 4.0 m/s. The GPS-derived
horizontal acceleration magnitude must be at most 18 m/s².

With a usable prior acceleration, the filter predicts the next north/east
velocity from the last accepted sample and its unsmoothed acceleration.
It skips a fix if the velocity residual exceeds `0.5 + 0.5 × 60 × Δt_GPS²`
in m/s, using the measurement interval in seconds.
The next fix still uses the last accepted velocity as its baseline.

The horizontal acceleration model uses course over ground to approximate the
motorcycle's heading. Slip, poor GPS conditions, vertical acceleration,
and the delay of velocity differentiation and smoothing can reduce accuracy.

## Accelerometer correction

The accelerometer measures specific force, which is acceleration minus
gravity. The filter predicts its reading by rotating the horizontal GPS/gyro
acceleration and the vertical gravity term into the motorcycle frame:

$$
\begin{aligned}
\mathbf h(\mathbf x)
 &= R_x(-\phi)\,R_y(-\theta)
    \begin{bmatrix}a_f & a_r & -g\end{bmatrix}^{\mathsf T},\\
X &= \cos(\theta)\,a_f+\sin(\theta)\,g,\\
W &= \sin(\theta)\,a_f-\cos(\theta)\,g,\\
Y &= \cos(\phi)\,a_r+\sin(\phi)\,W,\\
Z &= -\sin(\phi)\,a_r+\cos(\phi)\,W,\\
\mathbf h &= \begin{bmatrix}X & Y & Z\end{bmatrix}^{\mathsf T},\\[4pt]
H &=
\begin{bmatrix}
0 & -W & 0 & 0\\
Z & \sin(\phi)\,X & 0 & 0\\
-Y & \cos(\phi)\,X & 0 & 0
\end{bmatrix}.
\end{aligned}
$$

The adaptive smoothing stage uses the raw sample when it agrees with a
100 ms exponential average to within 0.60 m/s². Between 0.60 and 1.20 m/s²
of vector difference it blends toward the average, using the full average
above 1.20 m/s². A raw magnitude error greater than 5 m/s² skips both the
averaging update and accelerometer correction for that sample.

Before each 100 Hz correction, the EKF averages the current eligible
smoothed vector and the preceding eligible vector if the samples are
consecutive and 3 to 7 ms apart. At 200 Hz this cancels alternating
100 Hz vibration and adds 2.5 ms of nominal accelerometer delay. Each
tick saves the input to this two-tap filter, including on correction ticks.
Rejected samples and attitude resets break the pair. Without a valid pair
the correction uses only the current eligible vector. Gyro prediction and
the virtual brake's exponential average are unchanged.

`correct_axis()` updates X, Y, and Z sequentially and relinearizes after
each axis. For one measurement `zᵢ`, use the corresponding row `Hᵢ` and
the current covariance `P`:

$$
\begin{aligned}
\mathbf v &= P H_i^{\mathsf T},\\
S &= H_i \mathbf v + R,\\
K &= \frac{\mathbf v}{S},\\
\mathbf x &\leftarrow \mathbf x + K(z_i-h_i),\\
P &\leftarrow P - K\mathbf v^{\mathsf T}.
\end{aligned}
$$

The base per-axis measurement variance `R` is 4.0 (m/s²)² with GPS aiding.
When GPS aiding becomes eligible after a roll hold with usable GPS
throughout, a smoothstep ramp reduces the variance multiplier from 4 to 1
over 100 ms. Missing or unusable GPS acceleration selects the 16-to-1
ramp over 350 ms, including when it occurs during a roll hold. A GPS-aided
correction requires the quiet check or a measured magnitude within 2.5 m/s²
of the predicted magnitude `sqrt(forward² + right² + g²)`.

Throttle and braking can change body X specific force before the
GPS-derived forward acceleration catches up. The filter compares the raw
X sample with the X force predicted from pitch and forward acceleration.
It averages the signed difference with a 40 ms time constant to reduce the
effect of vibration. An absolute mismatch above 0.1 m/s² raises the body X
measurement variance quadratically, up to 256 times its base value at
0.3 m/s². The other axes keep their base measurement variance. As the
mismatch falls, the X multiplier returns to 1 so the accelerometer can
again correct pitch and the Y gyro bias at full weight.

The filter suppresses GPS-aided correction whenever the absolute
bias-corrected Euler roll rate exceeds 0.16 rad/s (about 9°/s) and for
450 ms after the last such sample. The hold lets differentiated and
smoothed GPS acceleration catch up after the roll rate drops at the apex.
On gyro-only samples, prediction advances the attitude and covariance
while keeping the bias estimates fixed.

Gravity aiding sets forward and right acceleration to zero. After
initialization it requires 500 ms of consecutive samples with unavailable
GPS acceleration, an inactive roll hold, absolute rates `p, q, r` below
0.03/0.04/0.02 rad/s respectively, and raw acceleration magnitude within
0.22 m/s² of gravity. A failed check restarts the window. The measurement
variance is at least 5.0 (m/s²)². A covariance-dependent floor also limits
each scalar correction to a fraction of its innovation of at most
`dt / (1.0 s + dt)`, so uncertainty accumulated during an outage cannot
cause an abrupt gravity correction when the gate opens.

## Wheelie detection

The detector uses predicted pitch above a 6.5 s road-grade estimate, a
recent nose-up gyro rate, fresh GPS speed, and near-upright roll. It
freezes the grade baseline during the event and scales accelerometer
measurement variance by 64 so gyro propagation dominates. A lift counts
after at least 250 ms above the hold thresholds. Pitch or speed below the
hold thresholds for 80 ms ends the event. Duration and GPS-speed distance
cover the qualifying samples, and the last counted event remains visible
after landing. The estimate describes attitude and motion consistent with
a wheelie. Physical wheel contact is unobserved.

## Initialization and reporting

Initialization requires 500 ms of consecutive quiet IMU samples. Quiet
means accelerometer magnitude within 0.5 m/s² of gravity, gyro magnitude
below 0.08 rad/s, and no movement latched from a valid GPS speed of at least
0.6 m/s. If movement has been latched, GPS loss keeps it latched until a
valid fix reports a lower speed. Start with the motorcycle still, since
the filter can initialize before it has GPS reception.

The startup gate uses uncompensated body rates. The filter averages body Z
over the accepted quiet samples. Motion, rejected tilt or an attitude reset
discards the window. Subtracting this mean from subsequent Z readings keeps
a constant offset from appearing as a turn in the lateral acceleration model.

$$
\begin{aligned}
\phi_0 &= \mathrm{atan2}(-f_y,-f_z),\\
\theta_0 &= \mathrm{atan2}\!\left(f_x,\sqrt{f_y^2+f_z^2}\right),\\
b_{x,0} &= p, \qquad b_{y,0} = q,\\
P_0 &= \mathrm{diag}(0.04,\;0.04,\;0.0025,\;0.0025).
\end{aligned}
$$

| BLE status | Interpretation |
| ---: | --- |
| 0 | No estimate is ready. Both angle fields are zero. |
| 1 | No accelerometer correction was applied at this sample. Gyro propagation can drift over time. |
| 2 | The estimate used gravity at initialization or after qualifying for GPS-less gravity correction. |
| 3 | The estimate used GPS-derived forward and gyro-derived lateral acceleration in its accelerometer correction. |

The status describes how the sample was produced. It provides no numerical
accuracy bound.

## Worked check

At 12 m/s and a right-turn rate of 0.5 rad/s, a steady turn produces about
6 m/s² of rightward acceleration. For a balanced turn with level pitch:

$$
a_r = 6\,\mathrm{m/s^2},
\qquad \phi = \mathrm{atan2}(6,\,9.80665) \approx +31.5^\circ.
$$

Substituting that roll into the
measurement model gives body Y near zero and body Z near −11.5 m/s².
The raw Y accelerometer alone would give little indication of the lean.

The host tests in `tests/test_lean_ekf.c` check static tilt, left and right
turns, GPS dropout, GPS week rollover, and an IMU timing gap. These cases
exercise the model and its signs. Installed mounting alignment and
on-motorcycle accuracy require separate measurements.


## Inferred braking

The EKF uses a 6.5 s road-pitch baseline. Positive pitch raises the nose, so the body-X gravity component is positive. For the virtual brake estimate the firmware subtracts `9.80665 * sinf(grade_rad)` from averaged body-X specific force. It uses only fresh APS and IMU data. The separate vehicle snapshot validity bit 11 marks the inferred brake signal; the event is not a physical brake switch measurement.
