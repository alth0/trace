/**
 * @file main.c
 * @brief Runs board hardware checks, then streams BMI270 motion data on FUNC.
 *
 * The startup checks run in sequence. After they finish, the firmware waits
 * for the active-low FUNC button before initializing the accelerometer and
 * gyroscope for continuous logging.
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "bmi270_imu.h"
#include "can_transceiver_test.h"

/** Logging tag for application startup messages. */
static const char *TAG = "HW_TEST";

/** Active-low FUNC button GPIO. */
#define FUNC_BUTTON_GPIO GPIO_NUM_14

/**
 * @brief Run startup hardware checks and wait for FUNC to start IMU streaming.
 *
 * The BMI270 chip-ID check and CAN self-test run first. GPIO14 is then treated
 * as an active-low input with a short debounce delay; pressing FUNC starts
 * sensor initialization and continuous motion-data logging.
 */
void app_main(void) {
    vTaskDelay(pdMS_TO_TICKS(500)); // Wait for power rails (3V3_ESP & 3V3_IMU) to stabilize

    bmi270_test_connection();
    can_transceiver_self_test();

    const gpio_config_t func_button_config = {
        .pin_bit_mask = 1ULL << FUNC_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&func_button_config));
    ESP_LOGI(TAG, "Press FUNC on GPIO14 to start BMI270 motion streaming");

    while (1) {
        while (gpio_get_level(FUNC_BUTTON_GPIO) != 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        vTaskDelay(pdMS_TO_TICKS(30));
        if (gpio_get_level(FUNC_BUTTON_GPIO) == 0) {
            break;
        }
    }

    ESP_ERROR_CHECK(bmi270_start_stream());
}
