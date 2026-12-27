#pragma once

#include <stdbool.h>

#include "driver/gpio.h"
#include "sdkconfig.h"

#ifndef CONFIG_MT07_BOARD_FUNC_ACTIVE_LOW
#define CONFIG_MT07_BOARD_FUNC_ACTIVE_LOW 0
#endif
#ifndef CONFIG_MT07_BOARD_STAT_ACTIVE_LOW
#define CONFIG_MT07_BOARD_STAT_ACTIVE_LOW 0
#endif

/* FUNC and STAT are optional on boards using a custom pinout. */
static inline esp_err_t mt07_gpio_init(int pin, gpio_mode_t mode,
                                     gpio_pullup_t pull_up, gpio_pulldown_t pull_down) {
    if (pin < 0) {
        return ESP_OK;
    }
    const gpio_config_t settings = {
        .pin_bit_mask = 1ULL << pin,
        .mode = mode,
        .pull_up_en = pull_up,
        .pull_down_en = pull_down,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&settings);
}

static inline esp_err_t mt07_func_init(void) {
    return mt07_gpio_init(CONFIG_MT07_PIN_FUNC, GPIO_MODE_INPUT,
                         CONFIG_MT07_BOARD_FUNC_ACTIVE_LOW ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
                         CONFIG_MT07_BOARD_FUNC_ACTIVE_LOW ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE);
}

static inline bool mt07_func_active(void) {
    return CONFIG_MT07_PIN_FUNC >= 0 &&
           gpio_get_level(CONFIG_MT07_PIN_FUNC) != CONFIG_MT07_BOARD_FUNC_ACTIVE_LOW;
}

static inline esp_err_t mt07_stat_set(bool on) {
    return CONFIG_MT07_PIN_STAT < 0 ? ESP_OK :
        gpio_set_level(CONFIG_MT07_PIN_STAT, on != CONFIG_MT07_BOARD_STAT_ACTIVE_LOW);
}

static inline esp_err_t mt07_stat_init(void) {
    const esp_err_t err = mt07_gpio_init(CONFIG_MT07_PIN_STAT, GPIO_MODE_OUTPUT,
                                        GPIO_PULLUP_DISABLE, GPIO_PULLDOWN_DISABLE);
    return err == ESP_OK ? mt07_stat_set(false) : err;
}
