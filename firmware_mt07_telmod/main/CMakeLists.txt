idf_component_register(SRCS "main.c" "lean_ekf.c" "lean_mount_calibration.c" "lean_mount_storage.c"
    PRIV_REQUIRES bmi270_imu gps_ubx ble_telemetry nvs_flash esp_driver_gpio)
