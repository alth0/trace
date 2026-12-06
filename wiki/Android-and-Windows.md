# Android recorder and Windows BLE simulator

**MT07 Telemetry** displays live raw acceleration and gyro readings,
GPS position, ground speed, and receiver quality. It saves the original
BLE fields as CSV for offline replay. The Windows simulator supplies the
same packet formats for testing without the board.

## Record from the board

1. Flash the [BLE sensor test](BLE-Telemetry.md#connect-to-the-ble-test) with
   the GPS replay characteristic `783b0005` and close any nRF Connect
   session on the board.
2. Tap **Connect to bletest**. Grant the Bluetooth permissions Android
   requests. The app scans for **MT07-BLE**.
3. For screen-off recording, tap **Disable battery optimization** under
   **Screen-off capture** and approve Android's prompt. Allow notifications
   to show and stop the capture from the foreground service notification.
4. Wait for GPS updates, tap **Start recording**, and stay still for at
   least one second so the offline EKF can initialize. You can then lock
   the phone or switch apps.
5. Tap **Mark event** to flag the next 100 ms of samples, starting from
   the timestamp of the next recorded sample. Overlapping taps extend
   the marked interval.
6. Tap **Stop recording** and **Export CSV**, then choose the capture and
   destination. The app stores captures in its private storage and
   finishes saving received samples if the board disconnects.

The foreground service keeps the BLE connection and holds a CPU wake lock
while recording. Android requires approval for the battery exemption. If
the prompt is unavailable, find the app in Android's battery optimization
settings. Force-stopping the app or restarting the phone ends the session.

See [Replay and simulation](Replay-and-Simulation.md) to turn the CSV into
estimated angles and an interactive report.

## Test with the Windows BLE simulator

Use Windows 10 version 2004 or newer with an enabled Bluetooth LE adapter
that supports peripheral mode. Use MT07 Telemetry 1.2 or newer for
simulator connections and 1.3 or newer for event markers.

Run `Mt07BleSimulator.exe`, then tap **Connect to simulator** on the
phone. Start recording during the first eight seconds at rest. The
36-second cycle includes acceleration, rapid left/right transitions, and
a temporary loss of GPS fix. Disconnect and reconnect to restart at rest.
Press Ctrl+C on Windows to stop the simulator.

The simulator advertises
`4d740700-92b6-4ceb-91e2-9214783b0101` so the app can distinguish it from
the board. It sends the [same packet formats](BLE-Telemetry.md#wire-fields)
on `0002`, `0003`, and `0005` at nominal rates of 60 Hz IMU and 10 Hz GPS.
Scheduling and BLE delivery affect observed rates.

## Build the host applications

Open [android_mt07_telmod](../android_mt07_telmod) in Android Studio with
JDK 17 and Android SDK 35. The minimum Android version is 8.0 (API 26).
From that directory, run `./gradlew assembleDebug` on macOS/Linux or
`.\gradlew.bat assembleDebug` on Windows. The debug APK appears at
`app/build/outputs/apk/debug/app-debug.apk` in the Android project.

To publish the simulator, install the .NET 10 SDK and run this from
`android_mt07_telmod/windows-simulator`.

```powershell
dotnet publish -c Release -r win-x64 --self-contained -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -o build/win-x64
.\build\win-x64\Mt07BleSimulator.exe
```

Use `win-arm64` for an ARM64 Windows PC. To check packet encoding and the
ride model without BLE, run `dotnet run -- --self-test` or pass
`--self-test` to the published executable.
