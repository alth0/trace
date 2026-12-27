# TurnScope Connect for Android

Select **TurnScope Core** for live TurnScope-Core gauges, a GPS trail, mounting calibration and `.mt07` recording. Select **BLE test** to record raw IMU and GPS to `.mt07`, with optional listen-only CAN capture in a separate `-gvret.csv`. Select **Simulator** for telemetry CSV recording from the Windows BLE peripheral. [Connection and recording guide](../../wiki/Android-and-Windows.md)

Use **Mark event** while recording to flag the next 100 ms of telemetry. Use **Export recording** to export each file. For a TurnScope Core capture, **Replay recording** opens the timeline with the saved lean, speed and GPS trail. The phone can replay exported `.mt07` files through **Open .mt07 file…**. [Desktop replay and file format](../../wiki/Replay-and-Simulation.md)

In the TurnScope Core context, perform **Calibrate gyro (CRT)** before **Calibrate accel and gyro (FOC)**. FOC requires a truly level, stationary module with sensor Z vertical and the engine off. Both are saved to ESP32 NVS. A new successful CRT clears the previous FOC. [Calibration procedure](../../wiki/03-Hardware-Mounting-and-Calibration.md#bmi270-fast-offset-compensation)

The Motorcycle CAN cockpit includes RPM, gear, ECU gear, TCS and power modes, front/rear wheel speeds, grip/actual/commanded throttle, wheel-speed-derived DECEL (m/s²), coolant and air temperatures, rear pulses and starter/neutral status. The source signals are recorded; DECEL is recomputed during timeline replay. [CAN signals](../../wiki/BLE-Telemetry.md#decoded-mt-07-can-telemetry)

Build with JDK 17 and Android SDK 35. From this directory, run `./gradlew assembleDebug` on macOS/Linux or `.\gradlew.bat assembleDebug` on Windows. The debug APK appears in `app/build/outputs/apk/debug/`. [Host build instructions](../../wiki/Android-and-Windows.md#build-the-host-applications)

The Street dashboard is shown with live telemetry and compatible recorded rides. It combines the segmented 0–12,000 RPM tachometer, gear, front/rear wheel speed (GPS fallback), wheel-speed-derived DECEL, coolant, air temperature, PWR and TCS. Odometer and fuel are displayed as unavailable.
