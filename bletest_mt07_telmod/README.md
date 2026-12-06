# MT-07 BLE sensor test

**MT07-BLE** streams raw BMI270 and FOXEER M10Q-250 data to nRF Connect
or the Android recorder. The GPS replay characteristic supplies velocity
and timing for offline lean estimation.

See the [BLE telemetry wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/BLE-Telemetry)
for build and connection steps and byte layouts. Use the
[replay guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Replay-and-Simulation)
to turn a capture into an EKF result.

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the NimBLE and packet-encoding APIs.
