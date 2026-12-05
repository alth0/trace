idf_component_register(SRCS "main.c"
                            "bmi270_imu.c"
                            "gps_ubx.c"
                            "can_transceiver_test.c"
                    INCLUDE_DIRS "."
                    REQUIRES bmi270 espressif__i2c_bus esp_driver_spi esp_driver_gpio esp_driver_twai esp_driver_uart esp_rom)