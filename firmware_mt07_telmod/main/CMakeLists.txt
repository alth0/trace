idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES bmi270 espressif__i2c_bus esp_driver_spi esp_driver_gpio esp_driver_twai esp_rom)