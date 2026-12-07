idf_component_register(SRCS "can_twai.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_twai
    PRIV_REQUIRES esp_driver_gpio)
