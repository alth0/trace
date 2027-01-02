# Longitudinal acceleration for TRACE

**Recommendation.** Trial a signed longitudinal g gauge with 25 ms pitch compensation.
Keep inferred braking independent. A closed throttle, an uphill coast and a brake
application can all reduce speed. This experiment measures acceleration error
and makes no claim about brake switch detection.

## What changes on the gauge

The 200 ms wheel window lags a change in acceleration. A forward accelerometer
responds quickly, but raising the front of the bike also increases its reading.
Subtracting the gravity projection using current EKF pitch removes most of that
effect. A slow road-grade baseline leaves suspension dive and front lift in the signal.

Medians over 100 randomized trials per maneuver. Braking errors are RMS in g,
with both estimate and truth clipped to the braking half of the scale. The
peak column is the 95th percentile of each trial's maximum absolute error on
the hard stop. Delay is the median time past the true half-amplitude crossing
on a separate 200 ms brake ramp, requiring six consecutive samples over the
threshold. It excludes BLE and screen refresh.

| Signal | Half braking | Hard stop | Peak P95 | 7° downhill stop | 8% rear underspeed |
|---|---:|---:|---:|---:|---:|
| Current wheel DECEL | 165 ms | 0.0662 | 0.1756 | 0.0567 | 0.1477 |
| Grade-compensated brake input | 70 ms | 0.0556 | 0.1023 | 0.0802 | 0.0556 |
| Pitch, raw | 5 ms | 0.0233 | 0.0800 | 0.0828 | 0.0233 |
| Pitch, 10 ms | 15 ms | 0.0152 | 0.0468 | 0.0822 | 0.0152 |
| Pitch, 25 ms | 25 ms | 0.0178 | 0.0431 | 0.0852 | 0.0178 |
| Pitch + rear wheel, 25 ms | 25 ms | 0.0186 | 0.0459 | 0.0375 | 0.0218 |
| GNSS, available samples | 525 ms | 0.1595 | 0.3337 | 0.1592 | 0.1595 |

GNSS covered a median 88.9% of the hard stop. Across the 1,400 moving runs
it covered 75.6% of the time on average. On samples shared by all methods
with true acceleration below −0.5 m/s², median per-ride braking RMSE was
0.0362 g for DECEL, 0.0114 g for pitch at 25 ms and 0.0091 g with wheel
correction. The common mask excludes outages and low-speed gaps.

## Signed acceleration

Positive means accelerating and negative means slowing down. Values are
median per-run RMSE in g within each maneuver. DECEL cannot show positive
acceleration. A dash means no valid estimate within the window.

| Maneuver | Grade input | Pitch 10 ms | Pitch 25 ms | Blend 25 ms | GNSS |
|---|---:|---:|---:|---:|---:|
| Acceleration ramps above 0.5 m/s² | 0.0559 | 0.0133 | 0.0205 | 0.0200 | 0.1610 |
| Two 160 ms torque cuts | 0.1320 | 0.0311 | 0.0608 | 0.0602 | 0.2053 |
| Engine braking surrogate | 0.0266 | 0.0069 | 0.0047 | 0.0045 | 0.0319 |
| Steady-speed corner | 0.0030 | 0.0072 | 0.0051 | 0.0045 | 0.0132 |
| Slalom | 0.0048 | 0.0124 | 0.0112 | 0.0045 | 0.0133 |
| 7° climb and crest | 0.0725 | 0.0193 | 0.0186 | 0.0053 | 0.0136 |
| Front lift | 0.1929 | 0.0089 | 0.0108 | 0.0112 | 0.1679 |
| Touchdown | 0.0890 | 0.0554 | 0.0538 | 0.0416 | 0.1950 |
| Braking without GNSS | 0.0583 | 0.0110 | 0.0127 | 0.0122 | — |
| Stationary with vibration | 0.0351 | 0.0433 | 0.0426 | 0.0068 | — |

The 10 ms filter tracks shifts better. The 25 ms filter lowers steady-corner
error standard deviation from 0.0063 to 0.0044 g and responds in 25 ms on
both ramps. On shared samples, median signed RMSE across moving rides fell
from 0.0102 to 0.0072 g with rear-wheel correction.

## What to verify on the bike

- **Stationary drift.** With a sustained synthetic 21 Hz harmonic, 97 of 100
  runs reported no gravity aiding from 2 to 60 s. The filter requires 500 ms
  continuously within the quiet limits, including a 0.22 m/s² acceleration
  magnitude band. Median pitch RMS was 2.43° versus 0.056° with the harmonic
  removed and the same noise draws. Pitch-only acceleration RMS rose from
  0.0082 g over the first three scored seconds to 0.0426 g across 58 s.
  Paired controls measured 0.0026 g over 58 s. Wheel correction can hide
  that drift on the gauge while the EKF pitch error remains. Compare a
  stationary engine-off recording with a warm idle before changing any gates.
- **Grade and slip.** The 25 ms pitch signal did worse than DECEL on the
  downhill stop. Wheel correction helped there, but added error during abrupt
  slip. A gradual 4% rear deficit passed some residual checks and happened
  to reduce RMSE to 0.0111 g in that profile. This is no proof of slip
  detection. Log wheel timestamps and compare against an independent speed
  reference. Check stale data, wheel loss and recovery before using the blend.

## Reproduce

Run in `trace_tools/trace_matlab` with a configured MATLAB C compiler.

```matlab
[scores, events] = evaluate_longitudinal(100, true);
```

[Scenario medians](acceleration_summary.csv) are a snapshot. The command
builds isolated MEX files and writes `scores.csv`, `summary.csv`, `timing.csv`,
`stationary.csv`, `nominal.mat` and `comparison.png` under `build/acceleration`.
The chart uses the nominal runs. Trial 0 is excluded from randomized statistics.
The summary uses the windows in `focusWindow` for Signed, BrakeDisplay, Peak
and FocusCoverage. Peak is the median maximum absolute error before clipping.
Matched columns span the ride after 2 s. The acceleration row uses
`AccelRMSE` on `steps`. Engine braking uses 12.5–16.9 s on `shifts`.

The test calls Core's C EKF with default GNSS aiding. All 15 nominal runs
matched the reference MEX exactly on roll, pitch and available GNSS acceleration.
Experimental outputs never feed back into the EKF. Ground truth is the time
derivative of horizontal speed divided by 9.80665. All filters are causal.

| Method | Implementation |
|---|---|
| A | Connect's rear-speed difference over 200 ms at 20 Hz. Convert deceleration magnitude to negative acceleration. Rear always available. |
| B | `virtual_brake_net_accel()` on the EKF's 100 ms body-X average and road-pitch baseline. No throttle or binary brake logic. |
| C | `(fx − g sin θ) / cos θ` with current EKF pitch. Raw or one-pole smoothing with `α = dt / (τ + dt)` at 5 ms intervals. Assumes negligible vertical acceleration. |
| D | Production GNSS speed regression when acceleration is valid and the fix age is at most 500 ms. |
| E | Add a slow bias correction to C. Compare 200 ms of rear speed change with mean raw C over the same interval assuming 15 ms wheel delay. Update at 20 Hz with a 0.5 s time constant for residuals below 1 m/s² in magnitude. Hold bias on rejection. |
| F | Full inverse rotation `cos θ fx + sin θ (sin φ fy + cos φ fz)` with 25 ms smoothing. Recovered noiseless horizontal acceleration on all profiles but offered little improvement with estimated attitude. |

Each 60 s profile uses seed 42 once and repeats with the same 100 parameter
sets across scenarios (1043–1142). IMU rate is 200 Hz with up to 1 ms timestamp
jitter. Gyro bias standard deviation is 0.01 rad/s per axis. The vibration
amplitude parameter spans 0.1–1.5 m/s². GNSS runs at 10 Hz with 0.02–0.15 m/s
velocity noise and 50–200 ms delay. Rear speed has 0.03 m/s noise and
5–35 ms delivery delay. DECEL sampling phase varies by 0–45 ms. Synthetic
wheels follow horizontal speed even on grades, which favors the blend.
Shifts, slip and suspension motion are prescribed. No road logs were used.

## Target size estimate

With ESP32-S3 GCC 15.2 and `-Os -ffunction-sections`, the isolated pitch
kernel used 69 bytes of code and 8 bytes of literals. The blend added 205
bytes of code, 8 bytes of literals and 204 bytes of state. These figures
exclude linked math helpers, startup, freshness handling and transport.
CPU time and complete firmware size remain unmeasured.

```sh
xtensa-esp32s3-elf-gcc -Os -ffunction-sections -c longitudinal_cost.c -o build/acceleration/cost.o
xtensa-esp32s3-elf-size -A build/acceleration/cost.o
```
