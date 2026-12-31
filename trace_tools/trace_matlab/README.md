# TRACE MATLAB

Run the production four-state lean EKF on a synthetic ride or recorded sensor
data. MATLAB generates the measurements, visualizes the estimate and scores
the error. The MEX module compiles `trace_core/main/lean_ekf.c` directly.

## Compare attitude with and without CAN velocity aiding

Run the following in this folder after changing firmware sources.

```matlab
build_mex
scores = compare_attitude(42:51)
compare_velocity('braking')
```

`compare_attitude` builds paired inputs for the original GNSS regression
and the integrated CAN/GNSS attitude EKF. The table gives mean per-run
roll and pitch RMSE, mean per-run peak absolute errors (degrees) and valid
fractions. Both builds are scored on the same jointly valid samples.
The last three cases repeat the corner with individual sources removed.
`trace_fused_mex(imu,gps,wheels)` takes an N-by-2 matrix in m/s, front then
rear, with NaN for every axis without a fresh observation on that IMU tick.
The standard dashboard continues to use the GNSS regression build.

`compare_velocity` isolates the two-state velocity filter for acceleration
plots. It does not apply the attitude filter's wheelie and correction gates.
Both comparisons use nominal 10 Hz front and 20 Hz rear observations, 20 and
15 ms delivery delays, 0.03 m/s wheel noise and 0.01 km/h quantization.
The wheelie test reduces front speed and stress adds rear slip during a
GNSS outage. These are synthetic inputs, not measured ECU characteristics.

## First run

Open `trace_dashboard.m` and press **F5**, or enter `trace_dashboard` in
the Command Window. The script runs all seven rides with the current MEX
build, prints a comparison table and starts synchronized 3D playback.
Use **Peak roll** or **Peak pitch** to pause at the largest absolute error.
Drag the time slider to inspect a sample. Choose Rear for lean and Side for pitch.

Edit the settings at the top to change the starting scenario, playback rate
or sensor settings. Set `traceTrials` above zero to run the existing randomized
Monte Carlo model for the initial scenario. The results remain in
`traceTrialsTable`. Inspect any ride with `traceRides.wheelie.r` (estimate)
or `traceRides.wheelie.b` (truth). The workspace variables `r,b,imu,gps`
refer to the initial selection. Switching the viewer leaves them unchanged.

## Compiler setup and regression checks

Open this directory in MATLAB. Use a recent MATLAB release with a configured
C MEX compiler. Synthetic rides need only base MATLAB. No ESP-IDF build or
connected board is required.

```matlab
mex -setup C
test_trace
[r,b,imu,gps] = run_simulation('corner');
animate_ride(r,b,2)
```

`test_trace` rebuilds the stock MEX module and exercises all seven scenarios,
repeatability, missing GPS and malformed timestamps. Run `build_mex` after
editing C sources or changing host configuration. The module uses the same
stock settings as the native simulator in `../sim_tools/host/sdkconfig.h`.
Local ESP-IDF menuconfig changes do not propagate automatically.

The stock 10 Hz filter estimates forward acceleration from eight accepted
GNSS speeds. Run `build_mex(struct('CONFIG_MT07_EKF_GPS_SPEED_WINDOW',2))`
to compare the original smoothed derivative. Windows 3 through 8 use a
least-squares fit once full. Restore stock settings with `build_mex()`.

## Rides

Each scenario runs for 60 s with 200 Hz IMU, 100 Hz correction slots and 10 Hz GNSS. Synthetic gyro samples use the 500 deg/s range. MotoLog replay retains the 1000 deg/s wire scale. The simulation does not reproduce the Bosch OSR4 frequency response. The initial
stationary interval gives the EKF time to initialize. Positive roll leans
right and positive pitch raises the nose. The animation uses a heading-following
camera with a schematic bike. It compares roll and pitch only.

| Name | Maneuver or disturbance |
| --- | --- |
| corner | Right and left coordinated turns at 17 m/s |
| dropout | Same turns with no GNSS epochs from 15 s until 26 s |
| stress | Dropout, a 20 ms vertical shock, gyro drift and a velocity spike |
| slalom | Alternating turns with a six-second period |
| braking | Straight-line deceleration and pitch dive |
| wheelie | Prescribed 17 degree lift during acceleration |
| hill | Turns on a changing grade with a seven-degree climb |

```matlab
p = sensor_settings();
p.mountError = [1 -0.5 0];  % residual rotation in degrees
p.latencyMs = 180;
p.jitterMs = 2;
[r,b] = run_simulation('stress',p);
disp(r.rmse)                % [roll pitch] in degrees
disp(r.coverage)            % fraction of samples with a valid estimate
animate_ride(r,b,4)
```

The kinematic model prescribes motion, then projects specific force and
angular rates onto forward-right-down axes. It assumes coordinated lean and
omits tire slip, suspension dynamics, sensor lever arms and road banking.
The noise, vibration and bias settings are illustrative. Timestamp jitter
perturbs reported times only. Startup vibration ramps in after one second.
Use real measurements to calibrate these assumptions before drawing
conclusions about road accuracy.

## Compare runs

```matlab
trials = monte_carlo(100,'dropout',42);
writetable(trials,'trials.csv')
histogram(trials.RollRMSE)
xlabel('Roll RMSE (deg)')
scores = tune_ekf()
```

Monte Carlo trials vary gyro bias, vibration, GNSS noise and delay with
repeatable seeds. Check coverage alongside errors. RMSE and peak exclude
uninitialized samples and are NaN for a completely invalid run.

Tuning rebuilds the local MEX file for each candidate using a temporary
header. Candidate columns are the firmware integers for angle Q, bias Q
and GNSS R in millionths, millionths and ten-thousandths respectively.
The score averages roll RMSE + pitch RMSE + 0.1 times the largest absolute
angle error across rides. Coverage below 98% gives infinite loss.
Candidates are ranked on corner, braking and dropout. Slalom, hill, stress
and wheelie are held out. The script restores the stock build on exit.
Avoid concurrent tuning sessions in this directory.

## Replay a ride

Configure MATLAB's Python environment with `pyenv` for the existing Python
capture decoder. Use one boot with raw IMU and GPS replay packets. Pass the
same mounting angles and sensor ranges used during recording.

```matlab
[r,imu,gps] = replay_ride('ride.mlog',[0 0 0],[8 1000]);
```

The second argument is sensor-to-body roll, pitch and yaw in degrees.
The third is accelerometer range in g and gyro range in degrees/s.
The decoder also accepts TRACE capture CSV files. It orders packets by
device time, keeps markers in `r.marked` and applies the stock 500 mm/s
speed accuracy limit. Missing BLE samples can change replay results.
Recordings have no independent attitude truth and receive no RMSE score.

## Custom inputs and internal state

Call `r = run_ekf(imu,gps)` with full real double matrices in chronological
order. Use one shared device clock with strictly increasing integer times
per stream. Split or rebase recordings across uptime wrap.

| Matrix | Columns |
| --- | --- |
| imu | uptime ms, body ax ay az in m/s^2, body p q r in rad/s |
| gps | arrival uptime ms, GNSS week time ms, north and east m/s, valid 0 or 1 |

Use `zeros(0,5)` for no GNSS. A stationary upright sample reads
`[0 0 -9.80665]`. The bridge processes GNSS arrivals through the current
IMU timestamp before each update, including ties. Each call starts fresh.

Angles and biases use radians and rad/s. `r.covariance(:,:,i)` follows
[roll, pitch, bias X, bias Y]. Invalid attitude rows use NaN.
Aiding codes are 0 invalid, 1 gyro, 2 gravity and 3 GNSS.
`gpsValid` reflects cached fix validity, which can remain set through an
outage. Use `aiding` for the correction actually applied. `recoveryMs`
contains elapsed and selected ramp duration. The output also includes
dynamic hold, road baseline in degrees, wheelie status and count, forward
acceleration and the filtered longitudinal residual.

## Native bridge test

From this directory with a host C compiler, run the following to check
batch timing and covariance layout without MATLAB.

```sh
cc -std=c17 -I../../trace_core/main -I../sim_tools/host -I../../components/bmi270_imu/include test_batch.c ../../trace_core/main/lean_ekf.c -lm -o test_batch
./test_batch
```
