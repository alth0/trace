# 04 · Simulation and validation

The native simulator compares the production EKF with known synthetic roll. Use it to compare filter changes under repeatable conditions. Use [recording replay](Replay-and-Simulation.md) to inspect actual sensor data.

## Run the simulator

On Windows, run the packaged `trace-simulate.exe`. To run from
source, use Python, Matplotlib, CMake, Ninja and a native GCC-compatible
C17 compiler. From the repository root, run the following command.

```sh
python -m pip install matplotlib
python trace_tools/sim_tools/simulate_lean_ekf/simulate_lean_ekf.py
```

The CMake host target links the production EKF and mounting calibration
with the stock Kconfig shim. The driver runs continuous GPS, a dropout,
the stress case, and the wheelie case. The output folder defaults to
`simulation-results/` in the working directory. Set `--output-dir` to
redirect outputs. [Desktop tools guide](../trace_tools/sim_tools/) ·
[C scenario generator](../trace_tools/sim_tools/simulate_lean_ekf/simulate_lean_ekf.c)

Copy baseline CSVs to another directory before rerunning. The following example compares two runs using the same outage window.

```sh
python trace_tools/sim_tools/simulate_lean_ekf/simulate_lean_ekf.py --outage-start 10 --outage-end 21 --baseline-dir previous-sim
```

| Output | Use |
| --- | --- |
| `lean_ekf.png` | Compare true and estimated roll and roll error. Use the CSV for aiding state. The shaded window identifies when the outage scenario stops providing samples. |
| `continuous.csv`, `dropout.csv` | Per-IMU-update time, truth, estimate, error, aiding code and scenario GPS availability. Estimates are empty until initialization. GPS availability describes the scenario input. The aiding code describes the filter output. |
| `lean_ekf_stress.png` | Compare true roll with the untared and tared estimates. Read these alongside the speed, longitudinal acceleration and error traces. The shaded band marks braking and turn-in. The dotted lines mark the bumps. |
| `lean_ekf_stress.csv` | Scenario truth, GPS epoch and receive times, tare, per-variant roll estimates and IMU frame differences. |

## Nominal 36-second ride

The model includes launch, a right turn, a straight and a left turn at zero pitch. It generates 100 Hz IMU and 10 Hz GPS data and derives true roll as `atan2(v * yaw_rate, g)`. Seeded uniform noise is ±0.08 m/s² per accelerometer axis, ±0.0015 rad/s per gyro axis and ±0.03 m/s per GPS velocity component. It adds gyro biases of +0.011 rad/s on X and −0.008 rad/s on Y, plus an X-axis drift of `0.0012 * max(t - 2, 0)` rad/s. Both runs receive the same noise sequence. The dropout run withholds GPS from 10 s to 21 s by default.

| Default run | Roll RMSE, full run | Roll RMSE, 10–21 s | Peak roll error during transitions |
| --- | ---: | ---: | ---: |
| Continuous GPS | 0.397° | 0.332° | 1.253° |
| GPS dropout | 0.492° | 0.402° | 1.773° |

The transition metric uses samples with a true roll rate of at least 1°/s in magnitude. In the dropout run, the first GPS-aided correction after GPS returns occurs at 22.12 s and produces a 0.0037° step after subtracting truth motion. Reception resumes at 21 s. The roll hold and measurement gates determine when GPS aiding resumes.

## Real-World MT-07 Stress Test

The 19-second synthetic ride launches to about 28 m/s, brakes at up to −7 m/s² with −5° pitch dive, then trail-brakes into a +35° corner. It accelerates at up to +5 m/s² with +4° pitch and crosses into a −35° corner in 0.95 s. The simulator integrates the path and builds 3D specific force and gyro data from that trajectory.

- GPS at 10 Hz arrives after a nominal 120 ms delay with ±20 ms jitter. The simulator keeps receiver epoch and delivery time separate. It adds ±0.12 m/s velocity noise per component and three brief deterministic spikes.
- The IMU combines seeded noise with an 85 Hz vibration term, scaled by throttle in the model. The vibration terms reach up to ±2.5 m/s² and ±0.015 rad/s. The IMU samples at 100 Hz, so the vibration is sampled above Nyquist and appears aliased. The model also injects two 20 ms upward pulses with an added peak of 2.5 g.
- The C harness rotates simulated IMU vectors for a +4° roll and −6° pitch sensor-to-motorcycle mounting correction, quantizes them to BMI270 counts and computes a stationary tare with the production calibration code. The run recovered +4.039° roll and −5.985° pitch for that correction. Aligned, untared and tared variants share the same ride. The paired no-bump and instant-GPS variants isolate those effects.

| Stress variant | Roll RMSE | Peak error, 10.50–12.80 s braking and turn-in | Peak error in bump windows |
| --- | ---: | ---: | ---: |
| Aligned IMU | 0.918° | 0.454° | 0.913° |
| Mounted without tare | 4.556° | 4.051° | 3.905° |
| Mounted with tare | 0.901° | 0.487° | 0.945° |
| Tared without bumps | 0.902° | 0.487° | 0.945° |
| Tared with instant GPS | 0.610° | 0.372° | 0.705° |

The maximum matched-run difference attributable to the bumps was 0.191°. This differs from the total roll error in the bump windows, which includes pre-existing tracking error. Instant GPS reduces error in this model, so GPS speed and forward-acceleration latency still matter.

These numbers are reproducible simulator outputs. Road accuracy requires synchronized independent roll reference measurements. A phone replay of BLE data is a check on the received stream and can differ from the live 100 Hz estimator. [Aiding and gates](02-Sensor-Fusion-and-EKF.md#accelerometer-correction) · [Android recording](Android-and-Windows.md) · [Replay](Replay-and-Simulation.md)

## Native regression tests

From `trace_core`, compile the focused C tests with the same host compiler. The example uses a POSIX-style shell. On Windows, use an `.exe` suffix for the output and run it using the shell's local executable syntax.

```sh
gcc -std=c17 -O2 -Wall -Wextra -Werror -I main -I ../components/bmi270_imu/include -I ../trace_tools/sim_tools/host main/lean_ekf.c tests/test_lean_ekf.c -lm -o test_lean_ekf
./test_lean_ekf
gcc -std=c17 -O2 -Wall -Wextra -Werror -I main -I ../components/bmi270_imu/include -I ../trace_tools/sim_tools/host main/lean_ekf.c main/lean_mount_calibration.c tests/test_lean_mount_calibration.c -lm -o test_lean_mount_calibration
./test_lean_mount_calibration
```

[EKF tests](../trace_core/tests/test_lean_ekf.c) · [Mounting tare tests](../trace_core/tests/test_lean_mount_calibration.c)

[Previous · Hardware mounting and calibration](03-Hardware-Mounting-and-Calibration.md) · [Home](Home.md)


## Virtual brake regression check

Run the standalone C test from the repository root with a native GCC-compatible compiler. It checks the firmware brake thresholds, 100 ms hold, a steady 10% uphill grade, a steep downhill grade and timestamp rollover.

```powershell
gcc -std=c17 -Wall -Wextra -Werror -I components/ble_telemetry/include trace_core/tests/test_virtual_brake.c -lm -o test_virtual_brake.exe
.\test_virtual_brake.exe
```

The configurable constants are in [virtual_brake.h](../components/ble_telemetry/include/virtual_brake.h).
