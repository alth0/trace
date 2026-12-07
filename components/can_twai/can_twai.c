/**
 * @file can_twai.c
 * @brief Apply the board's CAN wiring when creating a TWAI node.
 */
#include "can_twai.h"
#include "driver/gpio.h"

esp_err_t can_twai_new_node(twai_onchip_node_config_t config, twai_node_handle_t *node) {
    config.io_cfg.tx = GPIO_NUM_4;
    config.io_cfg.rx = GPIO_NUM_5;
    config.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    config.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    return twai_new_node_onchip(&config, node);
}
