# Android and Windows

**MT07 Telemetry** supports three connection contexts. Select the context and tap **Connect**. Grant the Bluetooth permissions Android requests. Disconnect nRF Connect before connecting the app to either ESP32 image.

| Context | Source | Recording and controls |
| --- | --- | --- |
| **Telemetry module** | `MT07-LEAN` | `.mt07` with raw IMU, GPS, live roll/pitch and calibration status. Speed and lean gauges, GPS trail, **Calibrate mounting** and timeline replay. |
| **bletest** | `MT07-BLE` | `.mt07` with raw IMU and GPS. Optional separate SavvyCAN GVRET Native `-gvret.csv`. |
| **Simulator** | Windows BLE peripheral | Raw IMU and GPS in the telemetry CSV layout used by desktop replay. |

The board supplies the GPS data. The live trail and recording work offline. In **Telemetry module**, **Load OpenStreetMap** enables online basemap tiles. [Android project](../android_mt07_telmod) · [BLE layouts](BLE-Telemetry.md#wire-fields)

## Record from the board

1. Flash [telemetry firmware](Telemetry-Firmware.md#set-up-the-board) or [bletest](BLE-Telemetry.md#connect-to-the-ble-test), then connect in the matching context.
2. For optional CAN in **bletest**, enable **Include CAN (GVRET CSV)** before recording. The board needs the CAN capture characteristic, a compatible ATT MTU and traffic at the configured bitrate. Capture is listen-only and defaults to 500 kbit/s. [CAN notification](BLE-Telemetry.md#can-notification)
3. Tap **Record telemetry (.mt07)**. Include an initial stationary interval for desktop replay. Tap **Mark event** to flag 100 ms of telemetry, starting at the next recorded sample's device timestamp. Overlapping marks extend the interval.
4. Tap **Stop recording** and **Export recording**. Pick a capture and a destination. Export the `.mt07` and optional `-gvret.csv` separately. CAN timestamps are device uptime in microseconds, while telemetry uses device uptime in milliseconds. Marker flags are stored with telemetry records.
5. For a capture from **Telemetry module**, use **Replay recording** to review the saved estimates. Use the timeline slider, Play, five-second skips, or **Previous mark** and **Next mark**. The gauges and the GPS cursor follow the replay position. **Open .mt07 file…** in the replay picker can open an exported capture. Use the [desktop replay guide](Replay-and-Simulation.md) to recompute the EKF from raw measurements.

### Screen-off capture

Start the capture while the app is visible. The foreground service holds a CPU wake lock during recording and provides a stop action in its notification. Allow notifications if Android prompts for them. Under **Screen-off capture**, **Disable battery optimization** opens Android's exemption prompt. Approve it or set the app's exemption in system settings. Service availability still depends on the system and BLE link. Disconnecting ends the current recording. [Capture service](../android_mt07_telmod/app/src/main/java/org/mt07/telmod/CaptureService.java)

## Test with the Windows BLE simulator

Use a Windows version supported by .NET 10 and an enabled Bluetooth LE adapter with peripheral role support. The project targets the Windows 19041 API level. Run `Mt07BleSimulator.exe`, then use **Simulator → Connect** on the phone. Start recording during the first eight seconds at rest. The 36-second ride includes acceleration, quick roll changes and a temporary invalid GPS fix. Disconnect and reconnect to restart the ride. Press Ctrl+C on Windows to stop the peripheral. [Microsoft .NET Windows support](https://learn.microsoft.com/en-us/dotnet/core/install/windows#supported-versions)

The simulated service UUID is `4d740700-92b6-4ceb-91e2-9214783b0101`. It reuses the `783b0002`, `783b0003` and `783b0005` characteristic layouts. Nominal rates are 60 Hz IMU and 10 Hz GPS. [BLE server](../android_mt07_telmod/windows-simulator/BleServer.cs) · [Simulated ride](../android_mt07_telmod/windows-simulator/SimulatedRide.cs)

## Build the host applications

Install JDK 17 and Android SDK 35. The app builds with the included Gradle wrapper and targets API 35. It supports Android 8.0 (API 26) and above. From `android_mt07_telmod`, run `./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug` on Windows. The APK is `app/build/outputs/apk/debug/app-debug.apk`. [Android build settings](../android_mt07_telmod/app/build.gradle)

Install the .NET 10 SDK to build the Windows simulator. Run this from `android_mt07_telmod/windows-simulator`.

```powershell
dotnet publish -c Release -r win-x64 --self-contained -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -o build/win-x64
.\build\win-x64\Mt07BleSimulator.exe
```

Use `win-arm64` and a matching output path for ARM64. Run `dotnet run -- --self-test` or pass `--self-test` to the published executable to check the packet and ride model without BLE. [Windows project](../android_mt07_telmod/windows-simulator/Mt07BleSimulator.csproj)

[Home](Home.md) · [Troubleshooting](Troubleshooting.md)
