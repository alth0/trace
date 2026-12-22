#ifndef BMI270_IMU_H
#define BMI270_IMU_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "bmi270_sample.h"

/**
 * @brief Configure and sample the BMI270 until requested to stop.
 *
 * When boot CRT is enabled, keep the assembly still until sampling starts.
 * A failed boot retrim falls back to the sensor's stored trim.
 *
 * @param stop_requested Optional callback that returns true to stop.
 * @param on_sample Callback for each complete accelerometer and gyroscope sample.
 * @return ESP_OK when stopped, or an initialization error.
 */
esp_err_t bmi270_stream_samples(bool (*stop_requested)(void),
                                void (*on_sample)(const bmi270_sample_t *));

/** Volatile gyroscope sensitivity trim registers, X/Y/Z. */
typedef struct {
    uint8_t gain[3];
} bmi270_gyro_trim_t;

/** ACC offset registers 0x71–0x73 and GYR offset registers 0x74–0x77.
 * The last byte contains only the six packed gyro offset high bits.
 */
typedef struct {
    uint8_t offsets[7];
} bmi270_foc_trim_t;

/** Start sampling with optional saved gyro gain registers restored after sensor reset. */
esp_err_t bmi270_stream_trimmed_samples(bool (*stop_requested)(void),
                                       void (*on_sample)(const bmi270_sample_t *),
                                       const bmi270_gyro_trim_t *trim);

/** Restore CRT gain and optional FOC offset registers before streaming. */
esp_err_t bmi270_stream_calibrated_samples(bool (*stop_requested)(void),
                                          void (*on_sample)(const bmi270_sample_t *),
                                          const bmi270_gyro_trim_t *trim,
                                          const bmi270_foc_trim_t *foc);

/** Run blocking CRT while the sensor is stationary and streaming is stopped.
 * Return the new gain registers after verifying that they can be restored.
 */
esp_err_t bmi270_calibrate_gyro(bmi270_gyro_trim_t *trim);

/** Run blocking accelerometer and gyro FOC after CRT.
 * The raw sensor Z axis must be vertical (+1g or -1g); keep the board level
 * and motionless throughout. Verify the offsets can be restored after reset.
 */
esp_err_t bmi270_calibrate_foc(const bmi270_gyro_trim_t *trim, bmi270_foc_trim_t *foc);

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
 * and gyroscope are configured for 100 Hz, with ranges of ±8 g and ±1000 °/s.
 * Keep the assembly still during the volatile retrim at initialization.
 * A row is printed when both sensors report fresh data.
 *
 * @code{.unparsed}
 * t_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps
 * @endcode
 *
 * The first field is the ESP-IDF log timestamp in milliseconds. Acceleration
 * is in g and angular velocity is in degrees per second.
 *
 * Read errors are logged and sampling continues until the stop callback
 * returns true. The function then attempts to disable both sensors.
 *
 * @param stop_requested Callback that returns true on the next FUNC press.
 * @retval ESP_OK Streaming stopped on request.
 *
 * @retval ESP_ERR_INVALID_STATE The SPI device has not been registered.
 * @retval ESP_FAIL Sensor initialization, configuration, or enablement failed.
 */
esp_err_t bmi270_start_stream(bool (*stop_requested)(void));

#endif
