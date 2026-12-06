# MT07 Telemetry for Android

Select **Telemetry module** and tap **Connect** with the
[telemetry firmware](../firmware_mt07_telmod).
The dashboard displays GPS speed, left or right lean, pitch, filter aiding,
and a GPS trail. Use **Load OpenStreetMap** to enable the online basemap.
The trail and capture continue to use the board's GPS data when the phone
has no internet connection.

1. Tap **Record telemetry (.mt07)** to start a compact recording. The app can
   continue capturing with the screen off.
2. Tap **Mark event** to flag samples for the next 100 ms of device time.
3. Stop the recording and tap **Replay recording** to view it in the app.
   The timeline moves the lean and speed gauges and the GPS cursor together.
   Use **Play**, the five-second skip buttons, or the timeline slider.
   Event marks appear in amber. **Previous mark** and **Next mark** jump
   directly to the nearest marked event in that direction.
4. Tap **Export recording** to save the file to a folder you can access
   from your PC. To replay an exported file in the app, choose **Open .mt07
   file…** in the replay picker.

Replay uses the lean estimate saved by the board and works offline. To run
the EKF again from raw measurements, use the
[firmware replay instructions](../firmware_mt07_telmod#android-companion).

Use **Calibrate mounting** while holding the motorcycle upright and still on
level ground. The app displays the outcome and the applied roll and pitch
offsets. The updated telemetry firmware saves successful calibration to
ESP32 flash and restores it at boot.

## bletest

Select **bletest** and tap **Connect**. The recording contains raw IMU and
GPS in `.mt07`, ready for the desktop EKF replay. Enable **Include CAN
(GVRET CSV)** before recording to also save a paired `-gvret.csv`. Use
**Export recording** to export each file. The CAN CSV uses SavvyCAN's
GVRET Native format. Both files share the board's uptime clock.

CAN capture requires the [CAN-enabled bletest firmware](../bletest_mt07_telmod).
It is listen-only and defaults to 500 kbit/s. The app shows captured CAN
frames and board queue drops while recording.

## Simulator

Select **Simulator** and tap **Connect** to use the Windows BLE simulator
with its telemetry CSV recording workflow.

Follow the [Android and Windows wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Android-and-Windows)
for setup, recording, and building the app. Follow
[Replay and simulation](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Replay-and-Simulation) to process a
capture and open the interactive EKF report.
