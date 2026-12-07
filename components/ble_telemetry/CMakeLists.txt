idf_component_register(SRCS "ble_telemetry.c" "telemetry_payload.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common bmi270_imu gps_ubx
    PRIV_REQUIRES bt esp_timer)
