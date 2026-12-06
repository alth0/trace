# MT-07 telemetry firmware

**MT07-LEAN** publishes GPS-aided estimates of motorcycle roll and pitch
alongside raw IMU and GPS telemetry. It is an experimental tool for
logging and controlled testing.

See the [telemetry firmware wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Telemetry-Firmware)
for flashing, IMU mounting, and BLE setup. For desktop tools, see
[Replay and simulation](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Replay-and-Simulation).
The [lean EKF math](lean_ekf.md) derives the prediction and correction
equations.

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the API and estimator reference.
