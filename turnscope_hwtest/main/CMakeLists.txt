idf_component_register(SRCS "main.c" "can_transceiver_test.c"
    PRIV_REQUIRES bmi270_imu gps_ubx can_twai turnscope_config)
