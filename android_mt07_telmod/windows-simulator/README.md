# MT07 BLE simulator for Windows

This console program acts as a BLE peripheral so MT07 Telemetry can display,
record, and export a simulated ride without an ESP32.

## Run

Use Windows 10 version 2004 or newer and an enabled Bluetooth LE adapter
that supports **peripheral mode**. Install MT07 Telemetry 1.2 or newer on a
nearby Android phone.

Run the published executable from this folder.

```powershell
.\build\win-x64\Mt07BleSimulator.exe
```

In the Android app, tap **Connect to simulator**. Start recording during
the initial eight seconds at rest, then export the CSV as usual. The ride
repeats every 36 seconds and includes acceleration, left/right corner
changes, and a temporary invalid GPS fix. Disconnect and reconnect to
restart from rest. Press **Ctrl+C** on Windows to stop advertising.

The simulator advertises service `4d740700-92b6-4ceb-91e2-9214783b0101`.
It uses the same [bletest payloads](../../bletest_mt07_telmod/README.md#gatt-payloads)
on characteristics ending in `0002`, `0003`, and `0005`. The timing targets
are 60 Hz for IMU and 10 Hz for each GPS characteristic. Windows scheduling
and BLE delivery can affect the observed rates.

## Build from source

With the .NET 10 SDK installed, publish a self-contained executable.

```powershell
dotnet publish -c Release -r win-x64 --self-contained -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -o build/win-x64
```

Use `win-arm64` in place of `win-x64` on an ARM64 Windows PC. To check the
packet encoding and ride scenario without a Bluetooth adapter, run
`dotnet run -- --self-test` or pass `--self-test` to the published executable.
