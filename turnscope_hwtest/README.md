# TurnScope Hardware Test

This ESP-IDF project checks the BMI270 SPI connection and runs a local TWAI self-test at boot. Press **FUNC** to stream IMU CSV. Press it again after release to switch to the FOXEER M10Q-250 UBX test. Keep the board still as the IMU stream starts for BMI270 retrim. [Bench workflow and plots](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Hardware-Test.md) · [CRT procedure](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/03-Hardware-Mounting-and-Calibration.md#bmi270-component-re-trimming)

Use **Board & Pinout Mapping** for GPS wiring and **GNSS / GPS Receiver** for baud rate. [Menuconfig](../wiki/Menuconfig.md) The default is ESP32 TX GPIO17, RX GPIO18 and 115200 baud. [Connector pinout](https://github.com/alth0/mt07-esp32s3-telmod/blob/main/wiki/Hardware.md#connectors)

For the API reference, run `doxygen Doxyfile` and open `doc/html/index.html`.
