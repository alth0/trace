idf_component_register(SRCS "bmi270_imu.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_timer esp_rom espressif2022__bmi270 espressif__i2c_bus)
