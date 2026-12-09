# MT-07 telemetry firmware

This ESP-IDF project runs the four-state roll/pitch EKF and advertises as **MT07-LEAN** over BLE. It builds with the shared BMI270, UBX and NimBLE ESP-IDF components under the repository root. [System architecture](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/01-System-Architecture.md) · [Firmware setup](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Telemetry-Firmware.md)

Flash the board, attach the external antenna and keep the motorcycle upright and still through BMI270 retrim and EKF initialization. Press and release **FUNC** to start a mounting tare. The firmware saves roll and pitch to ESP32 NVS and restores them on boot. Configure yaw under **IMU & Sensor Acquisition** in the [MT07 menu](../wiki/Menuconfig.md). [Mounting and calibration](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/03-Hardware-Mounting-and-Calibration.md)

## Android companion

Select **Telemetry module** and tap **Connect** in MT07 Telemetry. The app displays ground speed, roll, pitch, aiding and a GPS trail. Use **Calibrate mounting** to start the same mounting tare as FUNC. Record to `.mt07`, add markers, export the recording or review the saved estimate using the replay timeline. [Android workflow](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Android-and-Windows.md) · [Binary capture format](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md#binary-capture-format)

From this directory, extract the saved device estimate and generate an interactive HTML report with the following command.

```sh
python tools/replay_lean_ekf.py ride.mt07 --device-estimate --output board_lean.csv
```

To recompute from raw IMU and GPS, omit `--device-estimate`, use a native C17 compiler and pass the active mounting angles with `--mount ROLL PITCH YAW`. [Replay guide](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Replay-and-Simulation.md)

## EKF simulation

Run `python tools/replay_dashboard.py` for the local playback cockpit. Open an
MT07 capture, a telemetry or replay CSV, or an nRF Connect log. The built-in
sample includes corners, braking and a wheelie. Raw IMU and GPS captures can
be re-run with **EKF replay** to overlay recorded and recomputed attitude.
Use `--cc "C:\cygwin64\bin\x86_64-w64-mingw32-gcc.exe"` on Windows if GCC
is outside PATH. Start raw recordings at rest so the production EKF can
initialize. [Dashboard controls and build options](tools/replay_dashboard_web/README.md)

Run `python tools/simulate_lean_ekf.py` with Matplotlib and a GCC-compatible C17 compiler. The script generates `build-sim/lean_ekf.png` and `build-sim/lean_ekf_stress.png` with CSVs alongside them. [Simulation and metrics](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/04-Simulation-and-Validation.md) · [EKF equations](lean_ekf.md)

For interactive testing on Windows, build and launch the live simulator from this directory.

```powershell
python tools/build_live_ekf.py
.\build-sim\live_ekf.exe
```

Use `--cc` to select MinGW-w64 GCC by path. The executable runs the production EKF at 100 Hz and draws the last 15 seconds of simulated telemetry. Start upright and stationary so the EKF can initialize. The speed slider sets a cruise target. A nonzero acceleration or brake command overrides cruise and changes speed and pitch until the command returns to zero. A GPS dropout stops fixes so the ordinary EKF age limit takes effect.

## API reference

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`. [Documentation maintenance](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Documentation.md#doxygen-and-api-documentation)
