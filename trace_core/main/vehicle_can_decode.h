#pragma once

#include <stddef.h>
#include "vehicle_telemetry.h"

/** Decode one standard Classic CAN frame into the latest sensor snapshot. */
bool vehicle_can_decode(vehicle_can_sample_t *sample, uint32_t id,
                        const uint8_t *bytes, size_t length, uint32_t timestamp_ms);
