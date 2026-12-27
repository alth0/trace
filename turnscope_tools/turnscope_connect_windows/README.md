# TurnScope Connect for Windows

Native Windows BLE central for the telemetry module, bletest firmware and the Windows BLE simulator. It uses the same service UUIDs, packet layouts and recording formats as the [Android application](../turnscope_connect_android/).

## Run

Open `dist/TurnScopeConnect.exe` on a Windows 10 (version 2004 or later) or Windows 11 x64 PC with a Bluetooth LE adapter. Keep the entire `dist/` directory together. The published distribution includes the .NET runtime.

| Context | Advertised device | Recording |
|---|---|---|
| TurnScope Core | `TurnScope-Core` | `.mt07` with raw IMU, GPS, lean, mounting calibration and engine packets |
| BLE test | `TurnScope-BLE` | `.mt07`, optionally with a separate SavvyCAN GVRET Native `-gvret.csv` |
| Simulator | Simulator service UUID | Raw IMU and GPS CSV for offline EKF replay |

1. Enable Bluetooth, select the matching context and click **Connect**. Disconnect other BLE clients first.
2. Click **Start recording**. In bletest, enable CAN capture before recording if needed.
3. Use **Mark event** to flag the next 100 ms of telemetry, based on the board timestamp.
4. Click **Stop recording**. Files are stored under `Documents/MT07/Recordings`. Use **Export** to copy individual files or **Recordings folder** to access them.
5. Use **Open recording** for timeline replay of a `.mt07` recording, including Android captures. The timeline displays recorded markers, position, attitude and recorded engine telemetry, when available.

The cockpit displays RPM, gear, GPS speed, artificial horizon, attitude aiding mode, battery voltage and raw sensor readings. The Motorcycle CAN card includes wheel speeds, grip/actual/commanded throttle, wheel-speed-derived DECEL (m/s²), ECU gear, TCS/PWR, coolant and air temperatures, rear pulses and starter/neutral status. The source values are recorded in `.mt07`; DECEL is recomputed from wheel-speed snapshots during replay. The GPS route is available offline. **Load OpenStreetMap** enables online map tiles and sends the map tile coordinates to OpenStreetMap. The route and recordings are stored locally.

Perform **Calibrate gyro (CRT)** first, with the engine off and the module stationary. Then select **Calibrate accel and gyro (FOC)** only after physically verifying that the module is truly level, with the sensor Z axis vertical. Keep it stationary throughout. A new successful CRT clears the previous FOC. The firmware stores both in ESP32 NVS and restores the volatile compensation registers at boot. Perform mounting tare after installing the module. The Windows application sends the same one-byte calibration requests as Android over BLE.

During recording, the Windows process requests that automatic system sleep be suppressed. The window can be minimized and the display can turn off. Keep the application running and the Bluetooth link active. Disconnecting stops and saves the recording.

Connection progress shows the current BLE discovery or subscription operation. Use **Copy BLE log** to copy diagnostic details if the connection fails. The most recent attempt is stored in `%LOCALAPPDATA%/MT07/ble-connection.log`.

## Build from source

Install the .NET 10 SDK for Windows x64, then run in PowerShell from this folder.

```powershell
.\build.ps1 -SelfTest
```

The script publishes a self-contained executable and its runtime dependencies into `dist/`. The self-test checks packet decoding, recording compatibility, marker timing across the 32-bit timestamp wrap, CAN CSV formatting, replay and native UI initialization. Run the same check by starting `TurnScopeConnect.exe --self-test` and inspecting its exit code.

The ESP-IDF projects are independent of this host application.

[BLE protocol](../../wiki/BLE-Telemetry.md) · [Android and Windows](../../wiki/Android-and-Windows.md) · [Offline EKF replay](../../wiki/Replay-and-Simulation.md)

The Street dashboard appears in the live telemetry and replay views. It combines the segmented 0–12,000 RPM tachometer, gear, front/rear wheel speed (GPS fallback), wheel-speed-derived DECEL, coolant, air temperature, PWR and TCS. Odometer and fuel are displayed as unavailable.
