#pragma once

#include "esp_err.h"

/** Start interrupt-driven reception of MT-07 vehicle messages in listen-only mode. */
esp_err_t engine_can_start(void);
