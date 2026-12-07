/**
 * @file can_twai.h
 * @brief Board pin assignments for the ESP32-S3 TWAI node.
 */
#pragma once

#include "esp_twai_onchip.h"

/**
 * @brief Create a TWAI node wired to the board's SN65HVD230 transceiver.
 * @param config Node configuration with the caller's bitrate, queues and mode.
 *               The board supplies all GPIO assignments.
 * @param[out] node Handle of the newly created node.
 * @return Result of creating the ESP-IDF TWAI node.
 */
esp_err_t can_twai_new_node(twai_onchip_node_config_t config, twai_node_handle_t *node);
