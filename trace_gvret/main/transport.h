/**
 * @file transport.h
 * @brief Byte-stream interface used by the GVRET main loop.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Start the configured USB serial driver or Wi-Fi TCP listener.
 *
 * Call once before reading or writing. An initialization error is fatal.
 */
void gvret_transport_init(void);

/**
 * @brief Poll the host connection for incoming bytes without blocking.
 * @param[out] buffer Destination for received bytes.
 * @param[in] capacity Number of bytes available in the destination.
 * @return A positive byte count, zero when idle, or -1 when disconnected or
 *         when a new TCP client requires fresh parser state.
 */
int gvret_transport_read(uint8_t *buffer, size_t capacity);

/**
 * @brief Send a GVRET packet or batch to the current host.
 *
 * USB writes may be dropped if the driver cannot queue them in time. TCP
 * writes retry short sends and close the client on a timeout or socket error.
 *
 * @param[in] buffer Encoded GVRET bytes.
 * @param[in] length Number of bytes to send.
 */
void gvret_transport_write(const uint8_t *buffer, size_t length);
