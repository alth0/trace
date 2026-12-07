idf_component_register(SRCS "gps_ubx.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES esp_driver_gpio esp_driver_uart)
