# Pitch correction comparison

Keep the current production filter. Hard X/Z suppression improved the nominal
braking peak but produced the largest tail errors and most recovery failures.

[pitch_comparison.csv](pitch_comparison.csv) contains all eight ride profiles.
Angles are degrees. Each nominal ride uses sensor_settings() with seed 42.
The other columns summarize 100 matched Monte Carlo trials per profile using
the monte_carlo.m sampling scheme with seed 42 and sensor seeds 43 through 142.
P95 uses linear interpolation. RMSE excludes invalid samples. MeanHoldPercent
counts suppressed X/Z samples over the entire ride. Window peaks cover 14 to
17.5 s for braking and 14 to 19 s for trail braking. Other windows are blank.

MATLAB R2026b ran a separate experimental MEX compiled from a copy of lean_ekf.c
with stock host settings. Production mode matched the original MEX on the
first 13 output columns for all eight nominal rides. The trials used the same
input arrays across variants. Only GPS-assisted corrections changed.

- Z4, Z16 and Z64 multiply Z variance by 1 + (cap - 1) times the squared
  clipped residual fraction used for X (0.10 to 0.30 m/s^2).
- HardXZ skips X and Z above 0.30 m/s^2 absolute filtered longitudinal residual.
- TimedXZ skips them for 100 ms after triggering, then smoothsteps an extra
  variance factor from 16 to 1 over 150 ms. It rearms below 0.10 m/s^2 after
  recovery. All variants retain Y and the existing dynamic roll gate.
- Trail uses the stock cubic smoothstep profile. It adds 8 m/s from 3 to 8 s
  and removes 15 m/s from 14 to 19 s, restoring 7 m/s from 32 to 37 s.
  Yaw rate rises to 0.64 rad/s from 13 to 18 s and falls from 23 to 28 s.
  Pitch falls to -3.5 degrees from 14 to 15 s and returns from 18 to 19 s.

## Perturbation checks

On a straight version of the corner speed profile, add +2 or -2 degrees to
the pitch state once just after initialization or at 12 s. Keep covariance
unchanged. Recovery requires 100 consecutive samples within 0.5 degrees of
truth. Counts below cover 200 randomized runs per column. Later deceleration
and stopping may help recovery. These are synthetic sensitivity checks.

| Variant | Startup recovery takes over 10 s | No recovery by ride end after 12 s injection |
|---|---:|---:|
| Production | 20 | 0 |
| Z4 | 32 | 24 |
| Z16 | 49 | 63 |
| Z64 | 61 | 80 |
| HardXZ | 47 | 131 |
| TimedXZ | 29 | 9 |
