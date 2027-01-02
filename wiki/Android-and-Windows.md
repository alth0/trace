# Android and Windows

**TRACE Connect 2.0** opens on **Live**. For a normal ride, power up TRACE Core and select **Connect**. Grant Bluetooth access when prompted. To switch sources, disconnect and open **Diagnostics**.

| Bluetooth source | Device | Recording and controls |
| --- | --- | --- |
| **TRACE Core** | `TRACE-Core` | `.mlog` with IMU samples, GNSS position and velocity, recorded attitude, aiding mode, engine data and decoded CAN signals. |
| **BLE test** | `TRACE-BLE` | `.mlog` with raw IMU and GPS. Optional separate SavvyCAN GVRET Native `-gvret.csv`. |
| **Simulator** | Windows BLE peripheral | Raw IMU and GPS in the telemetry CSV layout used by desktop replay. |

The board supplies the GPS data. The live trail and recording work offline. Enable OpenStreetMap to load online map tiles for the visible area. [Android project](../trace_tools/trace_connect_android) · [BLE layouts](BLE-Telemetry.md#wire-fields)

## Record from the board

**Live** shows the horizon, lean angle, pitch, speed source, engine speed, gear, throttle grip, inferred braking and route. The RPM scale covers 0 to 12,000 rpm in 250 rpm segments. The red zone begins at 10,500 rpm. Speed uses the front wheel, then the rear wheel, then GNSS.

**Diagnostics** shows stream rates, IMU timing, GNSS data and individual CAN signals. Core infers braking from deceleration and grip position. Engine braking can also trigger it. A dash means the signal is unavailable.

Open **Device** for **Calibrate mounting** or **Firmware and updates**. Stop recording before starting maintenance. **Advanced sensor calibration** contains **Calibrate gyro (CRT)** and **Calibrate accel and gyro (FOC)**. Perform CRT first. FOC requires a truly level, stationary module with sensor Z vertical and the engine off. Core saves both in NVS. A new successful CRT clears the previous FOC. [Calibration procedure](03-Hardware-Mounting-and-Calibration.md#bmi270-fast-offset-compensation)

1. Connect to **TRACE Core** to record a ride. For **BLE test**, enable the optional GVRET CSV before recording if you need a separate CAN log. Capture requires the CAN characteristic, a compatible ATT MTU and traffic at the configured bitrate. Capture is listen-only and defaults to 500 kbit/s. [CAN notification](BLE-Telemetry.md#can-notification)
2. Select **Start recording**. Include an initial stationary interval for desktop replay. **Mark event** flags 100 ms of telemetry from the next recorded sample’s device timestamp. Overlapping marks extend the interval.
3. Select **Stop recording**. Open **Rides** on Android or **Recordings** on Windows. Use **Export** to copy a file. Export the optional `-gvret.csv` separately. CAN timestamps use device uptime in microseconds. MotoLog timestamps use milliseconds.
4. Choose **Review** to play the saved estimates. The speed and lean traces, gauges and map share a timeline. Use the marker controls or skip five seconds at a time. Choose **Open file** on Android or **Open recording** on Windows to review an external file without importing it. [Recompute the EKF in desktop Replay](Replay-and-Simulation.md)

### Screen-off capture

Start the capture while the app is visible. The foreground service holds a CPU wake lock during recording and provides a stop action in its notification. Allow notifications if Android prompts for them. Under **Device**, **Disable battery optimization** opens Android's exemption prompt. Approve it or set the app's exemption in system settings. Service availability still depends on the system and BLE link. Disconnecting ends the current recording. [Capture service](../trace_tools/trace_connect_android/app/src/main/java/org/mt07/telmod/CaptureService.java)

## Windows companion

The native Windows BLE central supports the same three connection contexts, recording formats, event marks and calibration commands as the Android app. It includes a live cockpit, an offline GPS trail with optional OpenStreetMap tiles, separate CAN capture in bletest and `.mlog` timeline replay.

Open `trace_tools/trace_connect_windows/dist/TRACEConnect.exe` after publishing. Install the .NET 10 SDK to rebuild from source, then run `.\build.ps1 -SelfTest` in `trace_tools/trace_connect_windows`. The published folder contains the runtime dependencies. During recording, the Windows process requests that automatic system sleep be suppressed. [Windows companion build and usage](../trace_tools/trace_connect_windows/README.md)

## Test with the Windows BLE simulator

Use a Windows version supported by .NET 10 and an enabled Bluetooth LE adapter with peripheral role support. The project targets the Windows 19041 API level. Run `TRACELabBleSimulator.exe`, then select **Simulator** in **Diagnostics** and choose **Connect** on the phone. Start recording during the first eight seconds at rest. The 36-second ride includes acceleration, quick roll changes and a temporary invalid GPS fix. Disconnect and reconnect to restart the ride. Press Ctrl+C on Windows to stop the peripheral. [Microsoft .NET Windows support](https://learn.microsoft.com/en-us/dotnet/core/install/windows#supported-versions)

The simulated service UUID is `4d740700-92b6-4ceb-91e2-9214783b0101`. It reuses the `783b0002`, `783b0003` and `783b0005` characteristic layouts. Nominal rates are 60 Hz IMU and 10 Hz GPS. [BLE server](../trace_tools/sim_tools/ble_simulator/BleServer.cs) · [Simulated ride](../trace_tools/sim_tools/ble_simulator/SimulatedRide.cs)

## Build the host applications

Install JDK 17 and Android SDK 35. The app builds with the included Gradle wrapper and targets API 35. It supports Android 8.0 (API 26) and above. From `trace_tools/trace_connect_android`, run `./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug` on Windows. The APK is `app/build/outputs/apk/debug/TRACEConnect-debug.apk`. [Android build settings](../trace_tools/trace_connect_android/app/build.gradle)

Build the Windows x64 BLE simulator with
`python trace_tools/sim_tools/build_windows.py --only ble_simulator` from
the repository root. The packager publishes the .NET runtime and a DLL
compiled from the firmware packet encoder. Pass `--self-test` to the
packaged executable to validate the packets and ride model without Bluetooth.
[Desktop tools build guide](../trace_tools/sim_tools/)

[Home](Home.md) · [Troubleshooting](Troubleshooting.md)
