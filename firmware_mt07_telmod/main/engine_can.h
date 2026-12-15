#pragma once

#include "esp_err.h"

/** Start interrupt-driven reception of the MT-07 engine message in listen-only mode. */
esp_err_t engine_can_start(void);
