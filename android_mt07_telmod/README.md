# MT07 Telemetry for Android

MT07 Telemetry connects to the [BLE test firmware](../bletest_mt07_telmod/README.md)
and shows live BMI270 acceleration and gyro readings, GPS position, ground
speed, and receiver quality. It records the BLE samples in a CSV that
the [firmware replay tool](../firmware_mt07_telmod/tools/replay_lean_ekf.py)
can read directly.

To try the same display and recording workflow without an ESP32, use the
[Windows BLE simulator](windows-simulator/README.md) and tap **Connect to simulator**.

## Capture and export

1. Flash the BLE test firmware with the GPS replay characteristic and
   close any nRF Connect connection to the board. The firmware allows one
   connection.
2. Tap **Connect to bletest** and grant the requested Bluetooth permissions.
   The app connects to the first nearby device advertising as **MT07-BLE**.
3. For screen-off capture, tap **Disable battery optimization** and approve
   Android's prompt. Allow notifications to see the running capture and stop
   it from the notification.
4. Wait for GPS updates, then tap **Start recording**. Keep the motorcycle
   still for at least one second before moving so the replay can initialize.
   You can then lock the phone or switch apps. The foreground service holds
   a CPU wake lock until the capture is saved.
5. Tap **Stop recording** and **Export CSV**. Pick a saved capture and an
   export location. Captures are saved in the app's private storage until
   exported. If the board disconnects, the app closes the current capture
   and keeps the samples it received.

Android requires you to approve the battery exemption for MT07 Telemetry.
If the prompt is unavailable, you can select the app from Android's battery
optimization settings. A force-stop or a device restart ends the capture.

Run the following command from the repository root to replay a recording.

```sh
python firmware_mt07_telmod/tools/replay_lean_ekf.py mt07-recording.csv --output lean.csv
```

The replay needs Python and a native GCC-compatible compiler. Use `--cc` to
choose a compiler and `--mount ROLL PITCH YAW` for the firmware's IMU mounting
angles in degrees. Its output contains time, estimated roll/pitch, and aiding
status.

## Capture format

Each row uses the board's unsigned 32-bit uptime in milliseconds. Sensor
values stay in the original integer units. Columns from other kinds are
empty. The IMU is published at a nominal 60 Hz and GPS at up to 10 Hz. The
file contains the notifications the phone received, so timing gaps are
visible in the timestamps. Use one device boot per capture.

| Row kind | BLE suffix | Fields |
| --- | --- | --- |
| `imu` | `783b0002` | Raw X/Y/Z accelerometer and gyro counts |
| `position` | `783b0003` | Position validity, latitude/longitude in 10⁻⁷ degrees, MSL altitude in mm, ground speed in cm/s, fix type, and satellites |
| `gps` | `783b0005` | GPS week time in ms, north/east velocity in mm/s, speed accuracy in mm/s, and position validity |

Use the `imu` and `gps` rows for EKF replay. The position rows are available
for plotting the route.

## Build

Open this folder in Android Studio with JDK 17 and Android SDK 35. The app
runs on Android 8.0 (API 26) or newer. To build from a terminal, run
`./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug`
on Windows. The APK is at `app/build/outputs/apk/debug/app-debug.apk`.
