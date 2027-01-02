# TRACE Connect for Android

Connect to **TRACE Core** and select **Start recording**. The recording controls stay visible across all four sections. **Mark event** flags the next 100 ms of telemetry using the board clock. **Stop recording** saves the ride as a MotoLog v1 file.

| Section | What you can do |
| --- | --- |
| Live | Monitor lean, pitch, aiding mode, speed, RPM, gear, throttle grip, inferred braking, battery voltage and the route. |
| Rides | Review, import, rename, export or delete a recording. Open a file directly to review it without importing it. |
| Device | Check the supply voltage, calibrate mounting or open firmware updates. Advanced sensor calibration contains CRT and FOC. Stop recording before starting maintenance. |
| Diagnostics | Check incoming stream rates, age, IMU packet timing, raw motion, GNSS and decoded CAN signals. Disconnect before switching to BLE test or Simulator. |

Speed uses the front wheel, then rear wheel, then GNSS. The gauge names the source. Inferred braking uses Core's validity and state bits. A dash means unavailable. GNSS distance integrates valid ground speeds and skips gaps over two seconds. Live statistics reset on connection and recording start. Replay statistics cover the full file, independent of the cursor.

Review shows recorded attitude, speed and lean history, route, markers and playback from 0.5× to 4×. The local summary cache is keyed by file name, size and modification time. A truncated final packet is ignored and the file is labeled incomplete.

BLE test records MotoLog with optional separate listen-only GVRET CAN CSV. Simulator records raw IMU and GNSS to CSV. [CAN signals](../../wiki/BLE-Telemetry.md) · [MotoLog format](../../wiki/MT07-Binary-Format.md)

Recording runs in the foreground service. The notification provides shortcuts to stop recording and disconnect. **Device** includes battery optimization settings for screen-off recording. Export from **Rides** to save app-private recordings elsewhere.

## Build and test

Use JDK 17 and Android SDK 35. Run `./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug` on Windows. The debug APK appears in `app/build/outputs/apk/debug/`.

The [cross-platform test script](../trace_connect_windows/test-connect.ps1) runs the Java data and recording tests on the host JVM and exchanges synthetic logs with the Windows app. It requires no BLE device. [Test instructions](../trace_connect_windows/README.md#cross-platform-tests)

[Calibration procedure](../../wiki/03-Hardware-Mounting-and-Calibration.md#bmi270-fast-offset-compensation)
