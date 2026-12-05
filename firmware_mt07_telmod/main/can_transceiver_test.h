#ifndef CAN_TRANSCEIVER_TEST_H
#define CAN_TRANSCEIVER_TEST_H

#include "esp_err.h"

/**
 * @brief Queue one CAN test frame using the on-chip TWAI controller.
 *
 * Creates and enables a 500 kbps node in self-test mode, then queues a
 * four-byte frame with standard ID 0x123. Self-test mode allows transmission
 * without an external CAN acknowledgment. Intended for one call at startup.
 *
 * @retval ESP_OK The transmit request was accepted.
 * @return The ESP-IDF error from node creation, enablement, or transmission.
 */
esp_err_t can_transceiver_self_test(void);

#endif
