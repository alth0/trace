# TurnScope BLE test

**TurnScope-BLE** streams raw BMI270 and u-blox M10 telemetry for nRF Connect or the Android app. The GPS replay characteristic supplies north/east velocity, receiver epoch and speed accuracy for offline EKF replay. Keep the board still during BMI270 retrim at stream startup. [Bring-up and BLE packet layouts](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/BLE-Telemetry.md) · [BMI270 retrim](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/03-Hardware-Mounting-and-Calibration.md#bmi270-component-re-trimming)

Use the Android **BLE test** context to record a `.mt07` file. Enable **Include CAN (GVRET CSV)** before recording to also write a separate `-gvret.csv`. CAN defaults to listen-only at 500 kbit/s. Change its settings under **CAN / TWAI Bus Interface** in the [TurnScope menu](../wiki/Menuconfig.md). Both files keep the board's uptime clock. [CAN notification](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/BLE-Telemetry.md#can-notification) · [Replay](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md)

For the API reference, run `doxygen Doxyfile` and open `doc/html/index.html`.
