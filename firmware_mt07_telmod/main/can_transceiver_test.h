#ifndef CAN_TRANSCEIVER_TEST_H
#define CAN_TRANSCEIVER_TEST_H

#include "esp_err.h"

/**
 * @brief Run a single-node TWAI self-test transmission.
 *
 * The fixed test frame is sent in self-test mode without requiring an
 * external CAN acknowledgement.
 *
 * @return ESP_OK if the frame is transmitted; an error otherwise.
 */
esp_err_t can_transceiver_self_test(void);

#endif
