#ifndef CAN_TRANSCEIVER_TEST_H
#define CAN_TRANSCEIVER_TEST_H

/**
 * @brief Run a single-node TWAI self-test transmission.
 *
 * The fixed test frame is sent in self-test mode without requiring an
 * external CAN acknowledgement.
 */
void can_transceiver_self_test(void);

#endif
