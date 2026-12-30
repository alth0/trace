# GNSS timing experiment

[Ride metrics](gnss_alignment.csv) compare seven timing policies using the
same trajectories and seeded trials as [the pitch comparison](pitch_comparison.md).
The regular MEX and firmware were unchanged. The zero-delay experimental
MEX matched the regular build on all nominal attitudes, aiding codes and
wheelie outputs. Each test ran 60 s. All variants were valid throughout
the common scoring interval from 1 s to 60 s. Angles are degrees.

NAV-PVT time of week sets the velocity difference interval. Local receipt
time controls freshness. At 10 Hz the difference is centered about 50 ms
before the latest fix. The recursive smoother has gain 0.4 and a low-frequency
delay of about 150 ms. On the nominal 10 ms IMU grid, holding a value for
ten updates adds 45 ms on average. Adding 80 ms simulated delivery gives
325 ms for slowly varying acceleration. This approximation breaks down
during fast changes, dropped fixes and smoothing restarts.

For delay D, process IMU sample t at local time t+D with only GNSS packets
already received then. Propagate roll and pitch from that state to the current
IMU time using buffered gyro samples and the delayed bias estimates. The
prediction is for display only. All other state, gates and event outputs
remain delayed. The latency+245 policy uses the known simulated delivery
delay per ride. This is a whole-filter delay experiment, not a test of
independently aligning speed and forward acceleration.

## Recovery

Inject a pitch error of either sign (2 degrees) at first initialization or
12 s into a straight ride. Count 100 consecutive samples within 0.5 degrees
as recovery. Each column covers 200 randomized tests. Times are measured
from the perturbation reaching the delayed filter. Stopping near the end
can help recovery.

| Delay ms | Startup over 10 s | Cruise median s | Cruise unrecovered at end |
|---|---:|---:|---:|
| 0 | 20 | 25.18 | 0 |
| 80 | 24 | 37.01 | 0 |
| 175 | 28 | 40.57 | 1 |
| 250 | 30 | 43.02 | 2 |
| 325 | 40 | 43.21 | 2 |
| 400 | 47 | 38.86 | 2 |
| Simulated latency + 245 | 44 | 42.49 | 1 |

Keep production timing for now. Investigate matching only the longitudinal
measurement over the actual velocity interval. Measure receiver latency
against a common time reference before choosing a physical delay.
