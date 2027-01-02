# TRACE Connect for Windows

Native Windows BLE central for the telemetry module, bletest firmware and the Windows BLE simulator. It uses the same service UUIDs, packet layouts and recording formats as the [Android application](../trace_connect_android/).

## Run

Open `dist/TRACEConnect.exe` on a Windows 10 (version 2004 or later) or Windows 11 x64 PC with a Bluetooth LE adapter. Keep the entire `dist/` directory together. The published distribution includes the .NET runtime.

Connect to **TRACE Core** and select **Start recording**. The recording controls stay visible across all four sections. **Mark event** flags the next 100 ms of telemetry using the board clock. **Stop recording** saves the ride as a MotoLog v1 file.

| Section | What you can do |
| --- | --- |
| Live | Monitor lean, pitch, aiding mode, speed, RPM, gear, throttle grip, inferred braking, battery voltage and the route. |
| Recordings | Review, import, rename, export or delete a recording. Open a file directly to review it without importing it. |
| Device | Check the supply voltage, calibrate mounting or open firmware updates. Advanced sensor calibration contains CRT and FOC. Stop recording before starting maintenance. |
| Diagnostics | Check incoming stream rates, age, IMU packet timing, raw motion, GNSS and decoded CAN signals. Disconnect before switching to BLE test or Simulator. |

Speed uses the front wheel, then rear wheel, then GNSS. The gauge names the source. Inferred braking uses Core's validity and state bits. A dash means unavailable. GNSS distance integrates valid ground speeds and skips gaps over two seconds. Live statistics reset on connection and recording start. Replay statistics cover the full file, independent of the cursor.

Review shows recorded attitude, speed and lean history, route, markers and playback from 0.5× to 4×. The local summary cache is keyed by file name, size and modification time. A truncated final packet is ignored and the file is labeled incomplete.

BLE test records MotoLog with optional separate listen-only GVRET CAN CSV. Simulator records raw IMU and GNSS to CSV. [CAN signals](../../wiki/BLE-Telemetry.md) · [MotoLog format](../../wiki/MT07-Binary-Format.md)

Recordings are stored in `Documents/MT07/Recordings`. Use **Recordings folder** or **Export file** to access CSV logs. The GPS route is available offline. Selecting OpenStreetMap enables online map tiles and sends tile coordinates to OpenStreetMap.

Perform **Calibrate gyro (CRT)** first, with the engine off and the module stationary. Then select **Calibrate accel and gyro (FOC)** only after physically verifying that the module is truly level, with the sensor Z axis vertical. Keep it stationary throughout. A new successful CRT clears the previous FOC. The firmware stores both in ESP32 NVS and restores the volatile compensation registers at boot. Perform mounting tare after installing the module. The Windows application sends the same one-byte calibration requests as Android over BLE.

During recording, the Windows process requests that automatic system sleep be suppressed. The window can be minimized and the display can turn off. Keep the application running and the Bluetooth link active. Disconnecting stops and saves the recording.

Connection progress shows the current BLE discovery or subscription operation. Use **Copy BLE log** to copy diagnostic details if the connection fails. The most recent attempt is stored in `%LOCALAPPDATA%/MT07/ble-connection.log`.

## Build from source

Install the .NET 10 SDK for Windows x64, then run in PowerShell from this folder.

```powershell
.\build.ps1 -SelfTest
```

The script publishes a self-contained executable and its runtime dependencies into `dist/`. The self-test checks packet decoding, recording compatibility, marker timing across the 32-bit timestamp wrap, CAN CSV formatting, replay and native UI initialization. Run the same check by starting `TRACEConnect.exe --self-test` and inspecting its exit code.

The ESP-IDF projects are independent of this host application.

[BLE protocol](../../wiki/BLE-Telemetry.md) · [Android and Windows](../../wiki/Android-and-Windows.md) · [Offline EKF replay](../../wiki/Replay-and-Simulation.md)

## Cross-platform tests

With JDK 17 on `JAVA_HOME` and the .NET 10 SDK installed, run the following in this directory.

```powershell
dotnet restore -r win-x64
.\test-connect.ps1
```

The script compiles the Java host tests, builds the Windows application and tests playback in both directions. It checks wraparound, event markers, invalid samples, stale streams, partial files and seek-independent statistics. Synthetic files and off-screen WPF renders are written to `../trace_connect_android/build/tests/`. The script does not use a BLE device or modify saved rides.
