idf_component_register(SRCS "main.c" "lean_ekf.c" "lean_mount_calibration.c" "lean_mount_storage.c"
                           "engine_can.c" "vehicle_can_decode.c" "gyro_trim_storage.c" "battery_voltage.c" "stat_led.c"
    PRIV_REQUIRES bmi270_imu gps_ubx ble_telemetry can_twai esp_timer esp_adc nvs_flash trace_config)
