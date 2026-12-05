/**
 * @file main.c
 * @brief Application startup, status LED, and FUNC button handling.
 */

#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "bmi270_imu.h"
#include "can_transceiver_test.h"
#include "gps_ubx.h"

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
    ESP_ERROR_CHECK(gpio_set_level(STAT_LED_GPIO, on));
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
 * @brief Debounce both edges of the active-low FUNC input.
 * @return True once per stable press.
 */
static bool func_pressed(void) {
    static bool raw_pressed;
    static bool stable_pressed;
    static TickType_t last_edge;

    const bool pressed = gpio_get_level(FUNC_BUTTON_GPIO) == 0;
    const TickType_t now = xTaskGetTickCount();
    if (pressed != raw_pressed) {
        raw_pressed = pressed;
        last_edge = now;
    }
    if (raw_pressed != stable_pressed && now - last_edge >= pdMS_TO_TICKS(30)) {
        stable_pressed = raw_pressed;
        return stable_pressed;
    }
    return false;
}

/**
 * @brief Blink STAT while waiting for FUNC, then turn it on solid.
 * @param self_tests_succeeded True toggles STAT every 500 ms. False toggles it
 * every 100 ms.
 */
static void wait_for_func_button(bool self_tests_succeeded) {
    const TickType_t blink_interval = pdMS_TO_TICKS(self_tests_succeeded ? 500 : 100);
    TickType_t last_toggle = xTaskGetTickCount();
    bool led_on = false;

    while (!func_pressed()) {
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
 * @brief Run startup checks and switch between IMU and GPS tests on FUNC.
 *
 * Runs the @ref bmi270_test_connection() and @ref can_transceiver_self_test()
 * checks in order. The first FUNC press starts IMU streaming. Each later
 * press stops the current test and starts the other.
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

    bool imu_mode = true;
    while (true) {
        ESP_LOGI(TAG, "Press FUNC to switch to the %s test", imu_mode ? "GPS" : "BMI270");
        esp_err_t err = imu_mode ? bmi270_start_stream(func_pressed) : gps_run_test(func_pressed);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "%s test failed (%s). Press FUNC to continue",
                     imu_mode ? "BMI270" : "GPS", esp_err_to_name(err));
            while (!func_pressed()) {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
        imu_mode = !imu_mode;
    }
}
