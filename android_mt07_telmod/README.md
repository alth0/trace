# MT07 Telemetry for Android

Select **Telemetry module** for live MT07-LEAN gauges, a GPS trail, mounting calibration and `.mt07` recording. Select **bletest** to record raw IMU and GPS to `.mt07`, with optional listen-only CAN capture in a separate `-gvret.csv`. Select **Simulator** for telemetry CSV recording from the Windows BLE peripheral. [Connection and recording guide](../wiki/Android-and-Windows.md)

Use **Mark event** while recording to flag the next 100 ms of telemetry. Use **Export recording** to export each file. For a Telemetry module capture, **Replay recording** opens the timeline with the saved lean, speed and GPS trail. The phone can replay exported `.mt07` files through **Open .mt07 file…**. [Desktop replay and file format](../wiki/Replay-and-Simulation.md)

Build with JDK 17 and Android SDK 35. From this directory, run `./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug` on Windows. The debug APK appears in `app/build/outputs/apk/debug/`. [Host build instructions](../wiki/Android-and-Windows.md#build-the-host-applications)
