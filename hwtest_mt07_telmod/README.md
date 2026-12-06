# MT-07 hardware test

This ESP-IDF application checks the BMI270 and TWAI interface at boot.
Use **FUNC** to switch between motion CSV streaming and the FOXEER
M10Q-250 UBX test.

Keep the board still when entering the IMU test. At initialization the
BMI270 runs component retrim and keeps the gyroscope gain in sensor RAM.
If retrim fails, the serial log reports the failure and the test starts
with the sensor's stored gain.

Start with the [hardware-test wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Hardware-Test)
for flashing, the STAT LED states, GPS setup, and serial plotting.

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the API reference, including `bmi270_start_stream()` and `gps_run_test()`.
