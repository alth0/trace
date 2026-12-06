set(sensor_dir "${CMAKE_CURRENT_LIST_DIR}/../../hwtest_mt07_telmod/main")
set(ble_dir "${CMAKE_CURRENT_LIST_DIR}/../../bletest_mt07_telmod/main")
idf_component_register(SRCS "main.c" "lean_ekf.c" "lean_mount_calibration.c" "lean_mount_storage.c"
    "${sensor_dir}/bmi270_imu.c" "${sensor_dir}/gps_ubx.c"
    "${ble_dir}/ble_telemetry.c" "${ble_dir}/telemetry_payload.c"
    PRIV_INCLUDE_DIRS "${sensor_dir}" "${ble_dir}"
    PRIV_REQUIRES bt nvs_flash bmi270 espressif__i2c_bus esp_driver_gpio
                  esp_driver_spi esp_driver_uart esp_rom esp_timer)
