# MT-07 BLE sensor test

**MT07-BLE** streams raw BMI270 and FOXEER M10Q-250 data to nRF Connect
or the Android recorder. The GPS replay characteristic supplies velocity
and timing for offline lean estimation.

Keep the board still at startup while the BMI270 runs component retrim
and applies the gyroscope gain in sensor RAM. If retrim fails, the serial
log reports the failure and streaming starts with the sensor's stored gain.

In the Android app, select **bletest** and tap **Connect**. The app records
IMU and GPS to `.mt07`. Enable **Include CAN (GVRET CSV)** before recording
to also save a paired `-gvret.csv` for SavvyCAN. Both files keep the board's
uptime clock, with microseconds in GVRET CSV and milliseconds in telemetry.

CAN uses TWAI in listen-only mode on the board's IO4 TX and IO5 RX pins.
Set the bitrate under **BLE CAN capture** in menuconfig. It defaults to
500 kbit/s. When the phone subscribes, the board sends Classic CAN data
frames on bus 0. Check the app's board queue drop count on a busy bus.

### CAN notification

The notify-only characteristic is `4d740700-92b6-4ceb-91e2-9214783b0007`.
The 4-byte little-endian queue drop count since subscribing is followed by
up to ten 21-byte records. The record layout is `<QIB8s`, with microsecond
uptime, CAN identifier with the extended-frame flag in bit 31, payload size,
and eight padded data bytes. Negotiate an ATT MTU of at least 28 before
subscribing. Unsubscribing stops TWAI capture.

See the [BLE telemetry wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/BLE-Telemetry)
for build and connection steps and byte layouts. Use the
[replay guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Replay-and-Simulation)
to turn a capture into an EKF result.

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the NimBLE and packet-encoding APIs.
