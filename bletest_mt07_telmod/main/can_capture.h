/**
 * @file can_capture.h
 * @brief Listen-only TWAI capture for the NimBLE telemetry service.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/**
 * @brief Set up the board's CAN controller and frame queue.
 * @return ESP_OK on success or an ESP-IDF error.
 */
esp_err_t can_capture_init(void);

/**
 * @brief Start or stop the CAN controller for a GATT subscription.
 * @param connection Subscriber's BLE connection handle.
 * @param enabled Whether notifications are enabled.
 */
void can_capture_subscribe(uint16_t connection, bool enabled);

/** Stop capture when the NimBLE host resets. */
void can_capture_stop(void);

/**
 * @brief Send queued CAN frames to the subscriber from the NimBLE host task.
 * @param value_handle CAN notification characteristic's GATT value handle.
 */
void can_capture_publish(uint16_t value_handle);
