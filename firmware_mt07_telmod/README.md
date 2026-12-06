# MT-07 telemetry firmware

**MT07-LEAN** publishes GPS-aided estimates of motorcycle roll and pitch
alongside raw IMU and GPS telemetry. It is an experimental tool for
logging and controlled testing.

See the [telemetry firmware wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Telemetry-Firmware)
for flashing, IMU mounting, and BLE setup. For desktop tools, see
[Replay and simulation](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Replay-and-Simulation).
The [lean EKF math](lean_ekf.md) derives the prediction and correction
equations.

With the motorcycle upright and level, press and release **FUNC** to calibrate
roll and pitch. Keep the motorcycle still while **STAT** is on. The firmware
saves a successful calibration to ESP32 flash and restores it at boot.
The serial console prints the angles for desktop replay. With no valid
saved tilt, the firmware uses the `menuconfig` angles. Yaw always comes
from `menuconfig`.

Keep the motorcycle still while the BMI270 initializes. It runs component
retrim (CRT) and applies the new gyroscope gain from sensor RAM until the
sensor resets. If retrim fails, initialization reloads the sensor's existing
trim and logs the error.

## Android companion

Flash this firmware, install [MT07 Telemetry for Android](https://github.com/alth0/mt07-esp32s3-telmod/tree/main/android_mt07_telmod),
select **Telemetry module**, and tap **Connect**. The dashboard shows GPS ground speed, live
lean and pitch, the filter's aiding mode, and a GPS trail. **Load OpenStreetMap**
requests tiles for the area displayed on the map. GPS and recording use the
board's BLE stream and work without internet access.

Use **Calibrate mounting** while the motorcycle is upright, level, and still.
The app shows progress, the result, and the applied offsets. The firmware
saves the same tilt whether calibration starts from the app or FUNC. If a
save fails, the firmware reports a rejected calibration and logs the reason
on the serial console.

Tap **Record telemetry (.mt07)** to save telemetry, **Mark event** to flag the next
100 ms, and **Export recording** to copy the file to your chosen folder. The
recorder continues in the foreground service with the screen off. At 60 Hz
for IMU and lean and 10 Hz for both GPS streams, a recording uses about 7.3 MB
per hour.

From this directory, open the live estimate recorded by the board in the
interactive browser report. This works without a C compiler.

```powershell
python tools/replay_lean_ekf.py ride.mt07 --device-estimate --output board_lean.csv
```

Omit `--device-estimate` to run a fresh EKF replay from the raw IMU and GPS
velocity records. A fresh replay uses one set of mounting angles throughout
the file, supplied with `--mount ROLL PITCH YAW` in degrees.

### Binary capture format

Version 1 begins with the seven ASCII bytes `MT07LOG` and version byte
`0x01`. Each record begins with a tag. The low seven bits are the last byte
of the GATT UUID, and bit 7 flags a marked sample. The fixed-size payload
immediately follows and matches the BLE characteristic in little-endian
order. Each payload begins with a 32-bit device uptime in milliseconds.

| Tag | Payload bytes | Layout | Contents following uptime |
| --- | ---: | --- | --- |
| `02` | 16 | `<I6h` | Raw accelerometer and gyro XYZ |
| `03` | 20 | `<IiiiHBB` | Latitude and longitude in 1e-7 degrees, altitude in mm MSL, speed in cm/s, fix with validity in bit 7, satellites |
| `04` | 9 | `<IhhB` | Signed roll and pitch in hundredths of a degree, aiding mode |
| `05` | 20 | `<IIiiI` | GPS week time in ms with fix validity in bit 31, north and east velocity and speed accuracy in mm/s |
| `06` | 11 | `<IhhhB` | Applied roll, pitch, and configured yaw in hundredths of a degree, calibration state |

Lean aiding values are 0 while initializing, 1 for gyro only, 2 for gravity
aided, and 3 for GPS aided. Positive roll is right lean. The calibration
characteristic accepts a write of `0x01` to start and reports 0 for idle, 1
for collecting, 2 for applied and initializing, 3 for complete, and 4 for
rejected. Binary recordings include the latest available calibration status
at the start, followed by any changes that occur during the recording.

## EKF simulation

Run `python tools/simulate_lean_ekf.py` with a native GCC-compatible
compiler and Matplotlib. Use `--cc` to select the compiler if needed.
The nominal GPS outage plot is `build-sim/lean_ekf.png`. The
**Real-World MT-07 Stress Test** plot and CSV share the name
`build-sim/lean_ekf_stress`.

The stress run combines hard braking, pitch changes, a quick chicane,
delayed and noisy GPS, engine vibration, and two vertical bumps. It
estimates a stationary tare with the production calibration code and
compares it with an uncorrected mount and an aligned IMU. The matched
instant-GPS and no-bump runs help isolate timing and road effects.

## API reference

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the API and estimator reference.
