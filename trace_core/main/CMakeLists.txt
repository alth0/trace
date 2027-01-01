set(velocity_sources)
if(CONFIG_MT07_EKF_CAN_VELOCITY_AIDING)
    list(APPEND velocity_sources "vehicle_velocity.c")
endif()

if(CONFIG_MT07_OTA)
    list(APPEND velocity_sources "maintenance.c")
endif()

idf_component_register(SRCS ${velocity_sources} "main.c" "lean_ekf.c" "lean_mount_calibration.c" "lean_mount_storage.c"
                           "engine_can.c" "vehicle_can_decode.c" "gyro_trim_storage.c" "battery_voltage.c" "stat_led.c"
    PRIV_REQUIRES bmi270_imu gps_ubx ble_telemetry can_twai esp_timer esp_adc app_update bt nvs_flash trace_config)
