/**
 * @file gps_ubx.c
 * @brief UART polling and UBX-NAV-PVT decoding for the FOXEER M10Q-250.
 */

#include "gps_ubx.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

/** Logging tag for the GPS test. */
static const char *TAG = "GPS_UBX";

/** Dedicated GPS UART. The debug console uses a separate interface. */
#define GPS_UART UART_NUM_1

#ifdef CONFIG_HWTEST_GPS_UART_PINS_SWAPPED
/** ESP32-S3 output pin connected to the receiver RX. */
#define GPS_TX_PIN GPIO_NUM_18
/** ESP32-S3 input pin connected to the receiver TX. */
#define GPS_RX_PIN GPIO_NUM_17
#else
/** ESP32-S3 output pin connected to the receiver RX. */
#define GPS_TX_PIN GPIO_NUM_17
/** ESP32-S3 input pin connected to the receiver TX. */
#define GPS_RX_PIN GPIO_NUM_18
#endif

/** Size of a u-blox M10 UBX-NAV-PVT payload in bytes. */
#define NAV_PVT_SIZE 92
/** Largest UBX payload the test follows while skipping unrelated messages. */
#define UBX_MAX_PAYLOAD 1024

/** The next byte expected in the current UBX frame. */
typedef enum {
    UBX_SYNC_1,
    UBX_SYNC_2,
    UBX_CLASS,
    UBX_ID,
    UBX_LENGTH_LOW,
    UBX_LENGTH_HIGH,
    UBX_PAYLOAD,
    UBX_CHECKSUM_A,
    UBX_CHECKSUM_B,
} ubx_state_t;

/** Incremental UBX parser state. Only the leading NAV-PVT-sized payload is retained. */
typedef struct {
    ubx_state_t state;               /**< Next field to read. */
    uint8_t message_class;           /**< Received class byte. */
    uint8_t message_id;              /**< Received message ID. */
    uint16_t length;                 /**< Payload length from the UBX header. */
    uint16_t received;               /**< Payload bytes consumed. */
    uint8_t checksum_a;              /**< First running checksum byte. */
    uint8_t checksum_b;              /**< Second running checksum byte. */
    uint8_t payload[NAV_PVT_SIZE];   /**< Payload prefix for messages used by the test. */
} ubx_parser_t;

/**
 * @brief Update the two-byte UBX checksum with one header or payload byte.
 * @param a First checksum byte.
 * @param b Second checksum byte.
 * @param byte Next byte to include.
 */
static void ubx_checksum_add(uint8_t *a, uint8_t *b, uint8_t byte) {
    *a += byte;
    *b += *a;
}

/**
 * @brief Advance the parser through one byte of mixed UART traffic.
 * @param parser Parser state preserved across UART reads.
 * @param byte Next UART byte.
 * @return True when a complete, checksum-valid UBX frame is available.
 */
static bool ubx_parse_byte(ubx_parser_t *parser, uint8_t byte) {
    if (parser->state >= UBX_CLASS && parser->state <= UBX_PAYLOAD) {
        ubx_checksum_add(&parser->checksum_a, &parser->checksum_b, byte);
    }

    switch (parser->state) {
    case UBX_SYNC_1:
        if (byte == 0xB5) {
            parser->state = UBX_SYNC_2;
        }
        break;
    case UBX_SYNC_2:
        if (byte == 0x62) {
            parser->checksum_a = 0;
            parser->checksum_b = 0;
            parser->state = UBX_CLASS;
        } else if (byte != 0xB5) {
            parser->state = UBX_SYNC_1;
        }
        break;
    case UBX_CLASS:
        parser->message_class = byte;
        parser->state = UBX_ID;
        break;
    case UBX_ID:
        parser->message_id = byte;
        parser->state = UBX_LENGTH_LOW;
        break;
    case UBX_LENGTH_LOW:
        parser->length = byte;
        parser->state = UBX_LENGTH_HIGH;
        break;
    case UBX_LENGTH_HIGH:
        parser->length |= (uint16_t)byte << 8;
        parser->received = 0;
        if (parser->length > UBX_MAX_PAYLOAD) {
            parser->state = byte == 0xB5 ? UBX_SYNC_2 : UBX_SYNC_1;
        } else {
            parser->state = parser->length == 0 ? UBX_CHECKSUM_A : UBX_PAYLOAD;
        }
        break;
    case UBX_PAYLOAD:
        if (parser->received < sizeof(parser->payload)) {
            parser->payload[parser->received] = byte;
        }
        if (++parser->received == parser->length) {
            parser->state = UBX_CHECKSUM_A;
        }
        break;
    case UBX_CHECKSUM_A:
        parser->state = byte == parser->checksum_a ? UBX_CHECKSUM_B :
                        byte == 0xB5 ? UBX_SYNC_2 : UBX_SYNC_1;
        break;
    case UBX_CHECKSUM_B:
        if (byte == parser->checksum_b) {
            parser->state = UBX_SYNC_1;
            return true;
        }
        parser->state = byte == 0xB5 ? UBX_SYNC_2 : UBX_SYNC_1;
        break;
    }
    return false;
}

/**
 * @brief Send either a NAV-PVT poll or a small RAM-only configuration request.
 * @param message_class UBX class.
 * @param message_id UBX message ID.
 * @param payload Message payload, or NULL for a poll.
 * @param length Payload size in bytes, up to 9.
 * @return ESP_OK if written, ESP_FAIL on a write failure, or ESP_ERR_INVALID_SIZE.
 */
static esp_err_t ubx_write(uint8_t message_class, uint8_t message_id,
                           const uint8_t *payload, uint8_t length) {
    uint8_t frame[17] = {0xB5, 0x62, message_class, message_id, length, 0};
    if (length > sizeof(frame) - 8) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (length != 0) {
        memcpy(&frame[6], payload, length);
    }

    for (size_t i = 2; i < (size_t)6 + length; ++i) {
        ubx_checksum_add(&frame[6 + length], &frame[7 + length], frame[i]);
    }
    const size_t frame_size = 8 + length;
    return uart_write_bytes(GPS_UART, frame, frame_size) == (int)frame_size ? ESP_OK : ESP_FAIL;
}

/**
 * @brief Enable UBX output on the receiver UART in volatile RAM.
 * @return Result of writing the UBX-CFG-VALSET frame.
 */
static esp_err_t enable_ubx_output(void) {
    const uint8_t valset[] = {
        0, 1, 0, 0,               // Version 0, RAM layer, reserved.
        0x01, 0x00, 0x74, 0x10,   // CFG-UART1OUTPROT-UBX (0x10740001).
        1,
    };
    return ubx_write(0x06, 0x8A, valset, sizeof(valset));
}

/**
 * @brief Decode a little-endian 32-bit UBX field.
 * @param bytes Four bytes of payload in wire order.
 * @return Decoded unsigned value.
 */
static uint32_t ubx_le32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

/**
 * @brief Print fix status and valid position from a NAV-PVT payload.
 * @param pvt Validated 92-byte payload.
 */
static void report_nav_pvt(const uint8_t *pvt) {
    const uint8_t fix_type = pvt[20];
    const uint8_t satellites = pvt[23];
    const bool position_valid = (pvt[21] & 1) && !(pvt[78] & 1) &&
                                fix_type >= 2 && fix_type <= 4;
    if (!position_valid) {
        ESP_LOGI(TAG, "UBX-NAV-PVT fix_type=%u satellites=%u, waiting for a valid position",
                 fix_type, satellites);
        return;
    }

    const double longitude = (int32_t)ubx_le32(&pvt[24]) * 1e-7;
    const double latitude = (int32_t)ubx_le32(&pvt[28]) * 1e-7;
    const double altitude_m = (int32_t)ubx_le32(&pvt[36]) * 1e-3;
    const double speed_m_s = (int32_t)ubx_le32(&pvt[60]) * 1e-3;
    ESP_LOGI(TAG, "UBX-NAV-PVT fix_type=%u satellites=%u lat=%.7f lon=%.7f "
                  "alt_msl=%.2f m speed=%.2f m/s",
             fix_type, satellites, latitude, longitude, altitude_m, speed_m_s);
}

/**
 * @brief Poll once a second and report checksum-valid PVT data until FUNC is pressed.
 * @param stop_requested Callback that reports the next FUNC press.
 * @return ESP_OK when stopped, or ESP_FAIL on a UART read or write error.
 */
static esp_err_t poll_nav_pvt(bool (*stop_requested)(void)) {
    const TickType_t poll_interval = pdMS_TO_TICKS(1000);
    const TickType_t silence_timeout = pdMS_TO_TICKS(5000);
    TickType_t last_pvt = xTaskGetTickCount();
    TickType_t last_poll = last_pvt - poll_interval;
    TickType_t last_report = last_poll;
    ubx_parser_t parser = {0};
    uint8_t bytes[128];

    esp_err_t err = enable_ubx_output();
    while (err == ESP_OK && !stop_requested()) {
        TickType_t now = xTaskGetTickCount();
        if (now - last_pvt >= silence_timeout) {
            ESP_LOGW(TAG, "No valid UBX-NAV-PVT received. Check GPS power, pin order, and baud rate");
            last_pvt = now;
            err = enable_ubx_output();
            if (err != ESP_OK) {
                break;
            }
        }
        if (now - last_poll >= poll_interval) {
            last_poll = now;
            err = ubx_write(0x01, 0x07, NULL, 0);
            if (err != ESP_OK) {
                break;
            }
        }

        int count = uart_read_bytes(GPS_UART, bytes, sizeof(bytes), pdMS_TO_TICKS(50));
        if (count < 0) {
            return ESP_FAIL;
        }
        if (count == 0) {
            parser.state = UBX_SYNC_1;
        }
        for (int i = 0; i < count; ++i) {
            if (ubx_parse_byte(&parser, bytes[i]) && parser.message_class == 0x01 &&
                parser.message_id == 0x07 && parser.length == NAV_PVT_SIZE) {
                last_pvt = xTaskGetTickCount();
                if (last_pvt - last_report >= poll_interval) {
                    report_nav_pvt(parser.payload);
                    last_report = last_pvt;
                }
            }
        }
    }
    return err;
}

esp_err_t gps_run_test(bool (*stop_requested)(void)) {
    const uart_config_t config = {
        .baud_rate = CONFIG_HWTEST_GPS_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(GPS_UART, &config);
    if (err != ESP_OK) {
        return err;
    }
    err = uart_set_pin(GPS_UART, GPS_TX_PIN, GPS_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        return err;
    }
    err = uart_driver_install(GPS_UART, 1024, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGI(TAG, "FOXEER M10Q-250 GPS test on UART1, TX GPIO%d, RX GPIO%d, %d baud",
             GPS_TX_PIN, GPS_RX_PIN, CONFIG_HWTEST_GPS_UART_BAUD);
    err = poll_nav_pvt(stop_requested);
    const esp_err_t cleanup = uart_driver_delete(GPS_UART);
    if (cleanup != ESP_OK) {
        ESP_LOGW(TAG, "GPS UART cleanup failed (%s)", esp_err_to_name(cleanup));
    }
    return err;
}
