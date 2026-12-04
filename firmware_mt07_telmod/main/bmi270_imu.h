#ifndef BMI270_IMU_H
#define BMI270_IMU_H

#include "esp_err.h"

/**
 * @brief Initialize the BMI270 SPI connection and read its chip ID.
 *
 * Leaves the SPI device initialized for subsequent sensor initialization.
 *
 * @return ESP_OK if the expected chip ID is read; an error otherwise.
 */
esp_err_t bmi270_test_connection(void);

/**
 * @brief Initialize the BMI270 and continuously log accelerometer/gyro data.
 *
 * @return ESP_FAIL if sensor initialization or configuration fails. On success,
 *         this function does not return because it owns the streaming loop.
 */
esp_err_t bmi270_start_stream(void);

#endif
