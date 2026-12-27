set(sources "main.c")
if(CONFIG_MT07_BLE_CAN_CAPTURE)
    list(APPEND sources "can_capture.c")
endif()
idf_component_register(SRCS ${sources}
    PRIV_REQUIRES bmi270_imu gps_ubx ble_telemetry can_twai bt nvs_flash esp_timer)
