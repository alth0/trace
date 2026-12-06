set(sensor_dir "${CMAKE_CURRENT_LIST_DIR}/../../hwtest_mt07_telmod/main")
set(can_sources)
if(CONFIG_MT07_BLETEST_CAN)
    list(APPEND can_sources "can_capture.c")
endif()
idf_component_register(SRCS "main.c" "ble_telemetry.c" "telemetry_payload.c" "${sensor_dir}/bmi270_imu.c" "${sensor_dir}/gps_ubx.c" ${can_sources}
    PRIV_INCLUDE_DIRS "${sensor_dir}"
    PRIV_REQUIRES bt nvs_flash bmi270 espressif__i2c_bus esp_driver_gpio
                  esp_driver_spi esp_driver_twai esp_driver_uart esp_rom esp_timer)
