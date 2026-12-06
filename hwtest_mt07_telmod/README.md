# MT-07 hardware test

This ESP-IDF application checks the BMI270 and TWAI interface at boot.
Use **FUNC** to switch between motion CSV streaming and the FOXEER
M10Q-250 UBX test.

Start with the [hardware-test wiki guide](https://github.com/alth0/mt07-esp32s3-telmod/wiki/Hardware-Test)
for flashing, the STAT LED states, GPS setup, and serial plotting.

Run `doxygen Doxyfile` from this directory and open `doc/html/index.html`
for the API reference, including `bmi270_start_stream()` and `gps_run_test()`.
