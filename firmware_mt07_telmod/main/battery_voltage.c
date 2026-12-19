#include "battery_voltage.h"

#include "ble_telemetry.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define BATTERY_TOP_KOHM 100u
#define BATTERY_BOTTOM_KOHM 22u
#define BATTERY_AVERAGE_COUNT 16
#define BATTERY_INTERVAL_MS 200
#define BATTERY_ADC_MAX_RAW 4095

static const char *TAG = "BATTERY";

static ble_battery_sample_t measure(adc_oneshot_unit_handle_t adc, adc_channel_t channel,
                                   adc_cali_handle_t calibration) {
    int total = 0;
    ble_battery_sample_t sample = {.timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000)};
    for (unsigned i = 0; i < BATTERY_AVERAGE_COUNT; ++i) {
        int raw;
        if (adc_oneshot_read(adc, channel, &raw) != ESP_OK || raw >= BATTERY_ADC_MAX_RAW) {
            return sample;
        }
        total += raw;
    }
    int pin_mv;
    if (adc_cali_raw_to_voltage(calibration, (total + BATTERY_AVERAGE_COUNT / 2) /
                                BATTERY_AVERAGE_COUNT, &pin_mv) != ESP_OK || pin_mv < 0) {
        return sample;
    }
    sample.millivolts = (uint16_t)(((uint32_t)pin_mv * (BATTERY_TOP_KOHM + BATTERY_BOTTOM_KOHM) +
                                  BATTERY_BOTTOM_KOHM / 2) / BATTERY_BOTTOM_KOHM);
    sample.valid = true;
    return sample;
}

void battery_voltage_run(void *arg) {
    (void)arg;
    adc_unit_t unit;
    adc_channel_t channel;
    adc_oneshot_unit_handle_t adc = NULL;
    adc_cali_handle_t calibration;
    esp_err_t err = adc_oneshot_io_to_channel(CONFIG_MT07_PIN_BATTERY_ADC, &unit, &channel);
    if (err == ESP_OK && unit != ADC_UNIT_1) {
        err = ESP_ERR_INVALID_ARG;
    }
    if (err == ESP_OK) {
        const adc_oneshot_unit_init_cfg_t config = {.unit_id = unit, .ulp_mode = ADC_ULP_MODE_DISABLE};
        err = adc_oneshot_new_unit(&config, &adc);
    }
    if (err == ESP_OK) {
        const adc_oneshot_chan_cfg_t config = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
        err = adc_oneshot_config_channel(adc, channel, &config);
    }
    if (err == ESP_OK) {
        const adc_cali_curve_fitting_config_t config = {
            .unit_id = unit, .chan = channel, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12,
        };
        err = adc_cali_create_scheme_curve_fitting(&config, &calibration);
    }
    if (err != ESP_OK) {
        if (adc) {
            adc_oneshot_del_unit(adc);
        }
        const ble_battery_sample_t sample = {.timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000)};
        ble_telemetry_submit_battery(&sample);
        ESP_LOGW(TAG, "Battery voltage unavailable (%s)", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Battery ADC on GPIO%d, divider %u/%u kOhm",
             CONFIG_MT07_PIN_BATTERY_ADC, BATTERY_TOP_KOHM, BATTERY_BOTTOM_KOHM);
    TickType_t last_wake = xTaskGetTickCount();
    for (;;) {
        const ble_battery_sample_t sample = measure(adc, channel, calibration);
        ble_telemetry_submit_battery(&sample);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(BATTERY_INTERVAL_MS));
    }
}
