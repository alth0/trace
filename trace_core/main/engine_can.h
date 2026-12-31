#pragma once

#include <stdint.h>

#include "esp_err.h"

/** Start interrupt-driven reception of MT-07 vehicle messages in the configured CAN mode. */
esp_err_t engine_can_start(void);

/** Timestamp of the latest decoded vehicle frame, or zero at startup. */
uint32_t engine_can_last_frame_ms(void);

/** Consume each newly received axle speed once, in units of 0.01 km/h. */
unsigned engine_can_take_wheels(uint16_t raw[2]);
