/**
 * @file main.c
 * @brief Runs board hardware checks, then streams BMI270 motion data on FUNC.
 *
 * The startup checks run in sequence. After they finish, the firmware waits
 * for the active-low FUNC button before initializing the accelerometer and
 * gyroscope for continuous logging.
 */

#include <stdbool.h>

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
/** Active-high status LED GPIO. */
#define STAT_LED_GPIO GPIO_NUM_21

/**
 * @brief Set the active-high status LED.
 * @param on True to illuminate the LED; false to turn it off.
 */
static void set_status_led(bool on) {
    ESP_ERROR_CHECK(gpio_set_level(STAT_LED_GPIO, on ? 1 : 0));
}

/** @brief Configure STAT as an output and start with it turned off. */
static void initialize_status_led(void) {
    const gpio_config_t status_led_config = {
        .pin_bit_mask = 1ULL << STAT_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&status_led_config));
    set_status_led(false);
}

/** @brief Flash STAT rapidly during the one-second startup stabilization wait. */
static void flash_status_led_during_boot(void) {
    bool led_on = false;
    for (int i = 0; i < 10; ++i) {
        led_on = !led_on;
        set_status_led(led_on);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    set_status_led(false);
}

/**
 * @brief Blink STAT while waiting for FUNC, then turn it on solid.
 * @param self_tests_succeeded True selects slow blink; false selects rapid blink.
 */
static void wait_for_func_button(bool self_tests_succeeded) {
    const TickType_t blink_interval = pdMS_TO_TICKS(self_tests_succeeded ? 500 : 100);
    TickType_t last_toggle = xTaskGetTickCount();
    bool led_on = false;

    while (1) {
        if (gpio_get_level(FUNC_BUTTON_GPIO) == 0) {
            vTaskDelay(pdMS_TO_TICKS(30));
            if (gpio_get_level(FUNC_BUTTON_GPIO) == 0) {
                break;
            }
        }

        TickType_t now = xTaskGetTickCount();
        if (now - last_toggle >= blink_interval) {
            led_on = !led_on;
            set_status_led(led_on);
            last_toggle = now;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    set_status_led(true);
}

/**
 * @brief Run startup hardware checks and wait for FUNC to start IMU streaming.
 *
 * The BMI270 chip-ID check and CAN self-test run first. GPIO14 is then treated
 * as an active-low input with a short debounce delay; pressing FUNC starts
 * sensor initialization and continuous motion-data logging.
 */
void app_main(void) {
    initialize_status_led();
    flash_status_led_during_boot();

    esp_err_t bmi270_test_result = bmi270_test_connection();
    esp_err_t can_test_result = can_transceiver_self_test();
    bool self_tests_succeeded =
        bmi270_test_result == ESP_OK && can_test_result == ESP_OK;
    if (!self_tests_succeeded) {
        ESP_LOGW(TAG, "Hardware self-test failed; STAT will continue blinking rapidly");
    }

    const gpio_config_t func_button_config = {
        .pin_bit_mask = 1ULL << FUNC_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&func_button_config));
    ESP_LOGI(TAG, "Press FUNC on GPIO14 to start BMI270 motion streaming");
    wait_for_func_button(self_tests_succeeded);

    ESP_ERROR_CHECK(bmi270_start_stream());
}
