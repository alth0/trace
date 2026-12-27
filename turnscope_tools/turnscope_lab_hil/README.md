# MT-07 CAN hardware-in-the-loop simulator

The HiL firmware runs on a second MT-07 telemetry board and generates the nine supplied vehicle CAN messages at their specified periodic rates. The device under test runs the normal `turnscope_core` image and receives those frames through its existing CAN decoder. A standalone Windows application controls the generator over the HiL board's native USB Serial/JTAG COM port.

## Run the bench test

1. Use an isolated two-board CAN bench bus, disconnected from the motorcycle. Power the boards separately over USB-C and connect J2 pin 2 (GND) to GND, pin 3 (CAN H) to CAN H and pin 4 (CAN L) to CAN L. Bridge `TX_EN1` on the HiL board so its transceiver can transmit. Bridge `TX_EN1` on the telemetry receiver for its default acknowledged receive mode. For a listen-only receiver, leave its `TX_EN1` open. Terminate each physical end with 120 Ω using the board's `TERM1` setting. Both firmware images must use the same nominal CAN bitrate (stock 500 kbit/s).
2. Flash the HiL board. Flash the other board with ordinary telemetry firmware. The HiL project defaults to TWAI no-ACK self-test with retransmission disabled, which permits a listen-only receiver on this bench.
3. Close serial monitors and open `dist/companion/TurnScopeLabHil.exe`. Select the HiL board's COM port, click **Connect**, and wait for the firmware identification. The simulator is paused on boot.
4. Click **Start CAN** and adjust RPM, actual/ECU gear, TCS, PWR, wheel speeds, rear pulses, throttle grip/valve/command, temperatures and starter/neutral status. **Crank 500 ms** pulses the starter and sets the first-start flag. Enable or disable each ID to exercise timeout handling. **Stop CAN** ends the schedule.
5. Connect the normal Android or Windows telemetry application to the receiver in its **TurnScope Core** context. Inspect the decoded cockpit or record a ride.

The HiL board requires its serial connection for continued transmission. If it receives no valid SET command for 2,000 ms (configurable in menuconfig), it stops scheduling frames. Bus-off stops the schedule. Correct the physical bus and reset the HiL board before restarting. The **TX/s** counters show transmissions completed by the controller. In no-ACK mode they do not prove reception by the other board.

## Street instrument display

Select **Street dash** from the HiL companion. The separate resizable cockpit shows a 0–12,000 RPM segmented sweep with a redline at 10,500 RPM, wheel speed and gear (green N in neutral), coolant and air temperature, a DECEL meter (m/s²), PWR and TCS. **Generator preview** follows the encoded manual controls or automated operating point even while CAN is paused. Select **Telemetry receiver (BLE)** after connecting the receiver in Validation to display the actual decoded data and respect its validity bits and notification freshness.

The DECEL meter displays the positive magnitude of speed loss over approximately 200 ms, preferring rear wheel speed and falling back to front wheel speed. The cockpit prefers front wheel speed and dash PWR, with rear wheel speed and engine PWR as fallbacks. STREET is the display label. Odometer and fuel level are shown as unavailable because their signals are absent from the current CAN mapping. The clock uses Windows local time.

The cockpit uses WPF's display-rate rendering callback, with an FPS counter showing the observed callback rate. The tachometer interpolates over 50 ms between RPM samples and reuses its cached drawing layers. Numeric readouts show the latest sampled telemetry. The serial command scheduler and BLE notification rates remain independent of the display refresh.

## Automated end-to-end validation

Open **Validation** in the HiL companion after connecting its serial port. Disconnect the regular Android or Windows BLE client and select **Connect telemetry BLE**. The HiL companion discovers `TurnScope-Core` and subscribes using the same Windows BLE transport and packet decoder as the regular Windows companion. It needs both the engine characteristic (`783b0008`) and the extended vehicle CAN characteristic (`783b000c`). Use the production firmware's default Street advertising mode.

The two connections operate concurrently. Start CAN in the main window for manual checks, or select a scenario and click **Run test**. The runner temporarily takes ownership of the generator, confirms the exact applied SET command using the serial status sequence, waits for the selected signals and firmware timeouts to settle, and checks three successive BLE observations. It verifies all exposed CAN values in native quantized units, the validity bits, the expected engine timeout values (RPM zero and gear 255), and updates from both BLE characteristics when enabled. Per-ID transmission rates must be within 5% or one frame of the scheduled count in the measurement window, with no failed/skipped frames or new controller bus errors. The bus load display estimates scheduled Classic CAN occupancy before variable bit stuffing.

Two scenarios are built in:

- **Ride and CAN dropout regression** uses key-on, starter, idle, acceleration, cruising, braking and gear-change operating points, followed by selective engine, wheel-speed/throttle, temperature/PWR and neutral dropouts and recoveries.
- **Signal extremes and validity** covers large signal values, independent front and rear speed, between-gears state, different power modes, temperature limits and neutral.

The ride operating points derive RPM and rear pulses from speed, illustrative overall gear ratios and a 1.98 m tyre circumference. They are repeatable synthetic operating points. You can save either scenario as JSON, edit its steps and load it again. Each step includes engineering-unit values, `HoldMs` and a decimal `FrameMask` (bits 0–8 in the table order below). Use a full-mask baseline (511) first. Leave at least one ID enabled in subsequent steps to keep extended BLE snapshots flowing. The companion enforces a minimum hold of 1,500 ms for normal steps, 2,700 ms with dash PWR disabled or 4,200 ms with temperatures disabled, covering the production 500/2,000/3,500 ms freshness limits. The built-in dropout cases allow additional margin.

Each completed step displays PASS or FAIL. Select a step to review the individual checks and export the overall report as JSON or CSV. A disconnected serial/BLE link or an aborted test produces an ABORTED report with completed checks retained. Generator output stops at the end or on abort. For an ACK test, select **Normal (acknowledging bench receiver)** in the HiL firmware menuconfig and bridge `TX_EN1` on both boards. The BLE comparisons also work when the HiL transmitter uses its default No-ACK mode.

## Wire layout and timing

All frames are standard 11-bit Classic CAN data frames. The encoder sets only the described signal bits on each editable template. The nominal rates total 283 frames/s.

| CAN ID | Rate | Default DLC | Fields |
|---|---:|---:|---|
| 0x27C | 100 Hz | 7 | RPM (big-endian raw × 100/256), gear (including 7), ECU gear, TCS, PWR, pulses, starter, first start |
| 0x383 | 10 Hz | 8 | Raw template (no decoded brake signal) |
| 0x512 | 1 Hz | 8 | Coolant, air temperature (raw × 0.625 − 30 °C) |
| 0x751 | 100 Hz | 8 | Neutral switch, meaningful with engine off (00, 60 or 70) |
| 0x756 | 20 Hz | 8 | Rear wheel speed (raw / 100 km/h) |
| 0x758 | 20 Hz | 8 | Throttle grip (raw × 100/31672), valve (raw × 100/2310.4) |
| 0x759 | 20 Hz | 8 | Commanded valve (raw × 100/144.4) |
| 0x765 | 10 Hz | 8 | Front wheel speed (raw / 100 km/h) |
| 0x76E | 2 Hz | 8 | Dash PWR (raw + 1) |

The prior `mt07.csv` capture establishes DLC 7 for 0x27C, DLC 8 for 0x751 and representative payload templates for those IDs. For the other seven IDs, DLC 8 and zero values in unspecified bits are the simulator defaults because their original complete frames were not captured. Edit the DLC and all eight template bytes in the companion to reproduce additional captured frames. The firmware rejects DLCs that would truncate defined fields. The application allows different ECU and actual gear values and independent front/rear speed, APS, TPS and commanded TPS.

The physical signal controls are quantized to native wire counts. Rear pulses are explicitly controllable counts per 10 ms frame (46 pulses per revolution), independent of speed. The neutral switch field has its engine-off meaning even when the frame is enabled while running. The implementation uses one persistent transmit buffer per ID, absolute deadlines, single-shot transmission and no catch-up bursts after a missed period.

## Build and flash from source

Open an ESP-IDF 6.1.1 terminal at this directory.

```powershell
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p COM5 flash
```

In the shared TurnScope menu, select CAN pins/bitrate and **HiL transmission acknowledgement**. No-ACK is the default and supports either receiver mode. Select Normal mode to test acknowledgments from the telemetry receiver. The default firmware configuration is ESP32-S3, 16 MB flash, no PSRAM, native USB serial transport.

The packaged `dist/firmware/` directory contains the bootloader, partition table, application image and relative `flash_args`. From that directory, using the ESP-IDF Python environment, flash the supplied images to the HiL board (replace COM5):

```powershell
python -m esptool --chip esp32s3 --port COM5 --baud 460800 --before default-reset --after hard-reset write-flash '@flash_args'
```

This writes the firmware partitions separately. The bench application's serial connection uses the native USB COM port at 115200 baud.

Build the Windows companion using the .NET 10 SDK:

```powershell
dotnet publish companion/TurnScopeLabHil.csproj -c Release -r win-x64 --self-contained true -o dist/companion
```

Keep the whole `dist/companion/` folder together. It contains the runtime, serial-port and Windows BLE dependencies. The build references the existing source files `BleLink.cs`, `Protocol.cs` and `BleDiagnostics.cs` from `turnscope_connect_windows`; the published app runs independently of that project's executable.

## Serial control protocol

ASCII, LF-delimited, protocol version 1. The host sends `HELLO`; the board replies `HELLO MT07-HIL 1 <bitrate_kbps> <no_ack> <watchdog_ms>`. A full atomic parameter command is:

```text
SET <seq> <run> <mask> <rpmRaw> <gear> <ecuGear> <tcs> <pwr> <pulses> <starter> <firstStart> <reserved> <coolantRaw> <airRaw> <neutralCode> <rearRaw> <frontRaw> <apsRaw> <tpsRaw> <commandRaw> <dashPwr> [<dlc>:<16hex> ...]
```

All integers are decimal. The mask uses bits 0–8 in table order. Boolean fields are 0/1, the legacy brake slot is reserved (send 0), both PWR values are 1–2, TCS is 0–2, and neutral codes are 0/96/112. Specify either no templates (defaults), or exactly nine template tokens in table order. The board acknowledges valid commands with `ACK <seq>`. `STOP` pauses transmission and returns `STOPPED`. The app sends updated atomic parameter commands and a periodic heartbeat.

Every 500 ms the board reports:

```text
STAT <uptime_ms> <applied_seq> <run_state> <mask> <can_state> <bus_errors> <TEC> <REC> <sent_0> <failed_0> <skipped_0> ... <sent_8> <failed_8> <skipped_8>
```

Run states are 0 idle, 1 running, 2 command watchdog expired, 3 bus off. CAN states are 0 error active, 1 warning, 2 passive, 3 bus off. Counters are cumulative uint32 values in frame table order.

## Verification

The host test encodes all nine CAN frames, passes them through the production telemetry decoder, checks the captured template DLCs, command validation, preservation of unknown nibble bits and steady periodic scheduling.

```powershell
cmake -S tests -B build-tests
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

The companion also exposes `TurnScopeLabHil.exe --self-test` for command encoding, scenario validation, production BLE packet decoding, value/validity comparison, CAN-rate checks and native UI initialization. Run the two-board scenario on the actual bench for physical CAN and BLE verification.

[MT-07 CAN decoder](../../turnscope_core/main/vehicle_can_decode.c) · [Vehicle telemetry protocol](../../wiki/BLE-Telemetry.md#decoded-mt-07-can-telemetry) · [Board hardware](../../wiki/Hardware.md)
