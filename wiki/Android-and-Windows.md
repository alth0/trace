# Android and Windows

**MT07 Telemetry** supports three connection contexts. Select the context and tap **Connect**. Grant the Bluetooth permissions Android requests. Disconnect nRF Connect before connecting the app to either ESP32 image.

| Context | Source | Recording and controls |
| --- | --- | --- |
| **Telemetry module** | `MT07-LEAN` | `.mt07` with raw IMU, GPS, live roll/pitch and calibration status. Speed and lean gauges, GPS trail, **Calibrate mounting** and timeline replay. |
| **bletest** | `MT07-BLE` | `.mt07` with raw IMU and GPS. Optional separate SavvyCAN GVRET Native `-gvret.csv`. |
| **Simulator** | Windows BLE peripheral | Raw IMU and GPS in the telemetry CSV layout used by desktop replay. |

The board supplies the GPS data. The live trail and recording work offline. In **Telemetry module**, **Load OpenStreetMap** enables online basemap tiles. [Android project](../tools_mt07_telmod/android_mt07_telmod) · [BLE layouts](BLE-Telemetry.md#wire-fields)

## Record from the board

The vehicle CAN cockpit displays RPM, gear and ECU gear, TCS/PWR, DECEL (m/s²), front and rear wheel speed, three throttle signals, temperatures, rear pulses and starter/neutral status. DECEL is the positive magnitude of speed loss over approximately 200 ms, using rear wheel speed with front wheel speed as a fallback. It also appears during replay. Freshness is shown independently for each CAN source. Both companions record these values in `.mt07` and show them during replay.

The **Telemetry module** context has separate **Calibrate gyro (CRT)** and **Calibrate accel and gyro (FOC)** actions. Perform CRT first. FOC requires a truly level, stationary module with sensor Z vertical and the engine off. Both are saved to ESP32 NVS. A new successful CRT clears the previous FOC. [Calibration procedure](03-Hardware-Mounting-and-Calibration.md#bmi270-fast-offset-compensation)

1. Flash [telemetry firmware](Telemetry-Firmware.md#set-up-the-board) or [bletest](BLE-Telemetry.md#connect-to-the-ble-test), then connect in the matching context.
2. For optional CAN in **bletest**, enable **Include CAN (GVRET CSV)** before recording. The board needs the CAN capture characteristic, a compatible ATT MTU and traffic at the configured bitrate. Capture is listen-only and defaults to 500 kbit/s. [CAN notification](BLE-Telemetry.md#can-notification)
3. Tap **Record telemetry (.mt07)**. Include an initial stationary interval for desktop replay. Tap **Mark event** to flag 100 ms of telemetry, starting at the next recorded sample's device timestamp. Overlapping marks extend the interval.
4. Tap **Stop recording** and **Export recording**. Pick a capture and a destination. Export the `.mt07` and optional `-gvret.csv` separately. CAN timestamps are device uptime in microseconds, while telemetry uses device uptime in milliseconds. Marker flags are stored with telemetry records.
5. For a capture from **Telemetry module**, use **Replay recording** to review the saved estimates. Use the timeline slider, Play, five-second skips, or **Previous mark** and **Next mark**. The gauges and the GPS cursor follow the replay position. **Open .mt07 file…** in the replay picker can open an exported capture. Use the [desktop replay guide](Replay-and-Simulation.md) to recompute the EKF from raw measurements.

### Screen-off capture

Start the capture while the app is visible. The foreground service holds a CPU wake lock during recording and provides a stop action in its notification. Allow notifications if Android prompts for them. Under **Screen-off capture**, **Disable battery optimization** opens Android's exemption prompt. Approve it or set the app's exemption in system settings. Service availability still depends on the system and BLE link. Disconnecting ends the current recording. [Capture service](../tools_mt07_telmod/android_mt07_telmod/app/src/main/java/org/mt07/telmod/CaptureService.java)

## Windows companion

The native Windows BLE central supports the same three connection contexts, recording formats, event marks and calibration commands as the Android app. It includes a live cockpit, an offline GPS trail with optional OpenStreetMap tiles, separate CAN capture in bletest and `.mt07` timeline replay.

Open `tools_mt07_telmod/windows_mt07_telmod/dist/Mt07Telemetry.exe` after publishing. Install the .NET 10 SDK to rebuild from source, then run `.\build.ps1 -SelfTest` in `tools_mt07_telmod/windows_mt07_telmod`. The published folder contains the runtime dependencies. During recording, the Windows process requests that automatic system sleep be suppressed. [Windows companion build and usage](../tools_mt07_telmod/windows_mt07_telmod/README.md)

## Test with the Windows BLE simulator

Use a Windows version supported by .NET 10 and an enabled Bluetooth LE adapter with peripheral role support. The project targets the Windows 19041 API level. Run `Mt07BleSimulator.exe`, then use **Simulator → Connect** on the phone. Start recording during the first eight seconds at rest. The 36-second ride includes acceleration, quick roll changes and a temporary invalid GPS fix. Disconnect and reconnect to restart the ride. Press Ctrl+C on Windows to stop the peripheral. [Microsoft .NET Windows support](https://learn.microsoft.com/en-us/dotnet/core/install/windows#supported-versions)

The simulated service UUID is `4d740700-92b6-4ceb-91e2-9214783b0101`. It reuses the `783b0002`, `783b0003` and `783b0005` characteristic layouts. Nominal rates are 60 Hz IMU and 10 Hz GPS. [BLE server](../tools_mt07_telmod/sim_tools/ble_simulator/BleServer.cs) · [Simulated ride](../tools_mt07_telmod/sim_tools/ble_simulator/SimulatedRide.cs)

## Build the host applications

Install JDK 17 and Android SDK 35. The app builds with the included Gradle wrapper and targets API 35. It supports Android 8.0 (API 26) and above. From `tools_mt07_telmod/android_mt07_telmod`, run `./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug` on Windows. The APK is `app/build/outputs/apk/debug/app-debug.apk`. [Android build settings](../tools_mt07_telmod/android_mt07_telmod/app/build.gradle)

Build the Windows x64 BLE simulator with
`python tools_mt07_telmod/sim_tools/build_windows.py --only ble_simulator` from
the repository root. The packager publishes the .NET runtime and a DLL
compiled from the firmware packet encoder. Pass `--self-test` to the
packaged executable to validate the packets and ride model without Bluetooth.
[Desktop tools build guide](../tools_mt07_telmod/sim_tools/)

[Home](Home.md) · [Troubleshooting](Troubleshooting.md)
