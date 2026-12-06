# MT07 BLE simulator for Windows

The simulator publishes synthetic IMU and GPS packets over BLE for testing the Android app without an ESP32-S3. Start the Windows executable, select **Simulator** in MT07 Telemetry and tap **Connect**. The app saves the simulated stream as telemetry CSV.

The .NET 10 project targets the Windows 19041 API level. Advertising requires a BLE adapter with peripheral role support. Use the .NET 10 SDK to build and run `dotnet run -- --self-test` to validate the simulator without a radio. [Windows simulator setup and build](../../wiki/Android-and-Windows.md#test-with-the-windows-ble-simulator)
