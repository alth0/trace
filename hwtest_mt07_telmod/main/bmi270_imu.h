#ifndef BMI270_IMU_H
#define BMI270_IMU_H

#include "esp_err.h"

/**
 * @brief Register the SPI device and verify the BMI270 chip ID.
 *
 * A successful check leaves the SPI device registered for
 * @ref bmi270_start_stream(). Call this once during startup.
 *
 * @retval ESP_OK The chip ID matches.
 * @retval ESP_FAIL The chip ID does not match.
 * @return An SPI driver error if setup or a transaction fails.
 */
esp_err_t bmi270_test_connection(void);

/**
 * @brief Configure the BMI270 and stream motion samples as CSV on stdout.
 *
 * Call @ref bmi270_test_connection() first to set up SPI. The accelerometer
 * and gyroscope are configured for 100 Hz, with ranges of ±4 g and ±1000 °/s.
 * A row is printed when both sensors report fresh data.
 *
 * @code{.unparsed}
 * t_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps
 * @endcode
 *
 * The first field is the ESP-IDF log timestamp in milliseconds. Acceleration
 * is in g and angular velocity is in degrees per second.
 *
 * @note On success this function stays in the sampling loop. Read errors
 * are logged and sampling continues.
 *
 * @retval ESP_ERR_INVALID_STATE The SPI device has not been registered.
 * @retval ESP_FAIL Sensor initialization, configuration, or enablement failed.
 */
esp_err_t bmi270_start_stream(void);

#endif
