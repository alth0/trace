# Longitudinal acceleration experiments

[Matched MATLAB results](longitudinal_trials.csv) use the eight trajectories,
noise ranges, window definitions and recovery checks in [pitch comparison](pitch_comparison.md).
RMSE and peaks are degrees. P95 is the linearly interpolated 95th percentile
across runs. Each method used the same sensor inputs. The screen used seeds
43 to 142 and the holdout used 1043 to 1142, with parameter streams seeded
42 and 1042 respectively. Nominal cases repeat the original seed 42 profile.
The holdout changes noise draws, not trajectories. The baseline matched the
production MEX on the first 13 columns of all eight nominal rides.

## Matched speed change

Integrate forward acceleration projected from body specific force using the
estimated tilt and trapezoidal integration. At accepted GNSS fixes, compare
the speed change over a 200, 400 or 800 ms window with the corresponding
interpolated IMU integral. Divide the difference by elapsed seconds and add
it to the current projected acceleration for the existing measurement model.
Fixed assumes 100 ms receiver delay. Known uses simulated latency. Fall back
to stock acceleration while filling the window. This approximation reuses
IMU data in the prediction of its own measurement. It does not account for
the resulting noise correlation. All six versions increased mean pitch RMSE.

## Speed fit

Keep the existing fix quality, velocity, speed and acceleration gates.
For N accepted fixes compute speed as hypot(north,east) in m/s and use
GNSS epoch seconds relative to the latest fix. Replace filtered forward
acceleration with sum((t-mean(t))*(v-mean(v))) / sum((t-mean(t))^2).
Use stock acceleration until the fit is full and clear the window when
the acceleration pair is invalid. No second smoothing stage follows the fit.
Speed for the lateral model, live IMU prediction and wheelie logic are unchanged.

At 10 Hz eight evenly spaced fixes span 700 ms and center the slope 350 ms
before the latest fix. Production also uses forward acceleration for virtual
braking. Check its onset and release timing before considering deployment.
The desktop prototype assumes one GNSS week and ordinary packet spacing.
Test week rollover, missing fixes, outliers, correlated noise and real rides
before changing firmware. No variant is a validated road accuracy estimate.
