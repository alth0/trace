#pragma once

#include <stddef.h>
#include <stdint.h>

void gvret_transport_init(void);

/* Returns the number of bytes read, zero when idle, or -1 to reset the parser. */
int gvret_transport_read(uint8_t *buffer, size_t capacity);

/* Writes a complete packet or batch. A blocked or broken TCP session is closed. */
void gvret_transport_write(const uint8_t *buffer, size_t length);
