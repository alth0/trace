/**
 * @file can_twai.c
 * @brief Apply the board's CAN wiring when creating a TWAI node.
 */
#include "can_twai.h"
#include "sdkconfig.h"

esp_err_t can_twai_new_node(twai_onchip_node_config_t config, twai_node_handle_t *node) {
    if (CONFIG_MT07_PIN_CAN_TX < 0 || CONFIG_MT07_PIN_CAN_RX < 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    config.io_cfg.tx = CONFIG_MT07_PIN_CAN_TX;
    config.io_cfg.rx = CONFIG_MT07_PIN_CAN_RX;
    config.io_cfg.quanta_clk_out = CONFIG_MT07_PIN_CAN_CLK_OUT;
    config.io_cfg.bus_off_indicator = CONFIG_MT07_PIN_CAN_BUS_OFF;
    return twai_new_node_onchip(&config, node);
}
