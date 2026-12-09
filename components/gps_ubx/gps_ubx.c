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

#define GPS_UART CONFIG_MT07_BOARD_GPS_UART_PORT

/* The hardware test polls and never applies the streaming settings. */
#ifndef CONFIG_MT07_GPS_NAV_SAT_DIVISOR
#define CONFIG_MT07_GPS_NAV_SAT_DIVISOR 0
#endif
#ifndef CONFIG_MT07_GPS_POLL_INTERVAL_MS
#define CONFIG_MT07_GPS_POLL_INTERVAL_MS 1000
#endif
#ifndef CONFIG_MT07_GPS_UBX_NMEA_OUTPUT
#define CONFIG_MT07_GPS_UBX_NMEA_OUTPUT 0
#endif

#define GPS_MEASUREMENT_MS (1000 / CONFIG_MT07_GPS_UPDATE_RATE_HZ)
#define UBX_U16_BYTES(value) ((value) & 0xFF), (((value) >> 8) & 0xFF)
#define UBX_U32_BYTES(value) UBX_U16_BYTES(value), UBX_U16_BYTES((value) >> 16)

/** Size of a u-blox M10 UBX-NAV-PVT payload in bytes. */
#define NAV_PVT_SIZE 92
/** NAV-SAT has an eight-byte header and twelve bytes per satellite (U1 count). */
#define UBX_MAX_PAYLOAD (8 + 12 * UINT8_MAX)
/** Largest transmitted VALSET payload, including its four-byte header. */
#define UBX_MAX_TX_PAYLOAD 41

enum {
    UBX_CLASS_ACK = 0x05,
    UBX_ACK_NAK = 0x00,
    UBX_ACK_ACK = 0x01,
    UBX_CLASS_CFG = 0x06,
    UBX_CFG_VALSET = 0x8A,
    UBX_CFG_VALGET = 0x8B,
    UBX_LAYER_RAM = 0x01,
    UBX_LAYERS_RAM_BBR = 0x03,
};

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
 * @brief Send a UBX frame used by the GPS tests.
 * @param message_class UBX class.
 * @param message_id UBX message ID.
 * @param payload Message payload, or NULL for a poll.
 * @param length Payload size in bytes, up to UBX_MAX_TX_PAYLOAD.
 * @return ESP_OK if written, ESP_FAIL on a write failure, or ESP_ERR_INVALID_SIZE.
 */
static esp_err_t ubx_write(uint8_t message_class, uint8_t message_id,
                           const uint8_t *payload, uint8_t length) {
    uint8_t frame[8 + UBX_MAX_TX_PAYLOAD] = {0xB5, 0x62, message_class, message_id, length, 0};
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
 * @brief Configure receiver output in RAM for streaming or just enable UBX for polling.
 * @param periodic Request periodic UBX navigation messages.
 * @return Result of writing the RAM-only UBX-CFG-VALSET frame.
 */
static esp_err_t configure_nav_pvt(bool periodic) {
    const uint8_t valset[] = {
        0, UBX_LAYER_RAM, 0, 0,         // Version 0, RAM layer, reserved.
        0x01, 0x00, 0x74, 0x10, 1,      // CFG-UART1OUTPROT-UBX enabled.
        0x02, 0x00, 0x74, 0x10, CONFIG_MT07_GPS_UBX_NMEA_OUTPUT, // CFG-UART1OUTPROT-NMEA.
        0x01, 0x00, 0x21, 0x30, UBX_U16_BYTES(GPS_MEASUREMENT_MS), // CFG-RATE-MEAS.
        0x02, 0x00, 0x21, 0x30, 1, 0,   // CFG-RATE-NAV, one solution per measurement.
        0x07, 0x00, 0x91, 0x20, 1,      // CFG-MSGOUT-UBX_NAV_PVT_UART1, every solution.
        0x16, 0x00, 0x91, 0x20, CONFIG_MT07_GPS_NAV_SAT_DIVISOR, // CFG-MSGOUT-UBX_NAV_SAT_UART1.
    };
    // The polled test only needs the four-byte header and the UBX output key.
    const uint8_t length = periodic ? sizeof(valset) : 9;
    return ubx_write(UBX_CLASS_CFG, UBX_CFG_VALSET, valset, length);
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
 * @brief Wait for a matching VALSET ACK or a RAM-layer UART1 baud readback.
 * @param command UBX-CFG message ID sent.
 * @param baud Expected UART1 baud for VALGET, or zero for VALSET.
 * @param timeout Maximum wait in FreeRTOS ticks.
 * @return ESP_OK for a matching reply, ESP_ERR_INVALID_RESPONSE for a NAK,
 *         ESP_ERR_TIMEOUT if no matching reply arrives, or ESP_FAIL on UART error.
 */
static esp_err_t wait_for_config_reply(uint8_t command, uint32_t baud, TickType_t timeout) {
    ubx_parser_t parser = {0};
    uint8_t bytes[128];
    const TickType_t start = xTaskGetTickCount();
    for (TickType_t elapsed = 0; elapsed < timeout; elapsed = xTaskGetTickCount() - start) {
        const TickType_t remaining = timeout - elapsed;
        const TickType_t read_wait = pdMS_TO_TICKS(20);
        const int count = uart_read_bytes(GPS_UART, bytes, sizeof(bytes),
                                          remaining < read_wait ? remaining : read_wait);
        if (count < 0) {
            return ESP_FAIL;
        }
        if (count == 0) {
            parser.state = UBX_SYNC_1;
        }
        for (int i = 0; i < count; ++i) {
            if (!ubx_parse_byte(&parser, bytes[i])) {
                continue;
            }
            if (parser.message_class == UBX_CLASS_ACK && parser.length == 2 &&
                parser.payload[0] == UBX_CLASS_CFG && parser.payload[1] == command) {
                if (parser.message_id == UBX_ACK_NAK) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                if (command == UBX_CFG_VALSET && parser.message_id == UBX_ACK_ACK) {
                    return ESP_OK;
                }
            }
            if (command == UBX_CFG_VALGET && parser.message_class == UBX_CLASS_CFG &&
                parser.message_id == UBX_CFG_VALGET && parser.length == 12 &&
                parser.payload[0] == 1 && parser.payload[1] == 0 &&
                ubx_le32(&parser.payload[4]) == UINT32_C(0x40520001) &&
                ubx_le32(&parser.payload[8]) == baud) {
                return ESP_OK;
            }
        }
    }
    return ESP_ERR_TIMEOUT;
}

/**
 * @brief Set the host baud and confirm UART communication with a RAM-layer VALGET.
 * @param baud UART1 baud rate to probe.
 * @return Result of switching baud, sending the probe, or validating the reply.
 */
static esp_err_t probe_uart_baud(uint32_t baud) {
    const uint8_t request[] = {
        0, 0, 0, 0,             // Version 0, RAM layer, position 0.
        0x01, 0x00, 0x52, 0x40, // CFG-UART1-BAUDRATE.
    };
    esp_err_t err = uart_set_baudrate(GPS_UART, baud);
    if (err == ESP_OK) {
        err = uart_flush_input(GPS_UART);
    }
    if (err == ESP_OK) {
        err = ubx_write(UBX_CLASS_CFG, UBX_CFG_VALGET, request, sizeof(request));
    }
    // At 9600 baud, an existing NMEA burst can delay the configuration reply.
    const TickType_t timeout = pdMS_TO_TICKS(baud == 9600 ? 1000 : 500);
    return err == ESP_OK ? wait_for_config_reply(UBX_CFG_VALGET, baud, timeout) : err;
}

/**
 * @brief Find the receiver and move it to the configured baud if it is at a fallback rate.
 * @return ESP_OK after verifying communication at the chosen baud, or the relevant error.
 */
static esp_err_t connect_m10(void) {
    const uint32_t baud_rates[] = {CONFIG_MT07_GPS_UART_BAUD, 230400, 38400, 115200, 9600};
    const uint8_t baud_valset[] = {
        0, UBX_LAYERS_RAM_BBR, 0, 0,
        0x01, 0x00, 0x52, 0x40, UBX_U32_BYTES(CONFIG_MT07_GPS_UART_BAUD), // CFG-UART1-BAUDRATE.
    };

    for (size_t i = 0; i < sizeof(baud_rates) / sizeof(baud_rates[0]); ++i) {
        if (i != 0 && baud_rates[i] == baud_rates[0]) {
            continue;
        }
        esp_err_t err = probe_uart_baud(baud_rates[i]);
        if (err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_RESPONSE) {
            continue;
        }
        if (err != ESP_OK || i == 0) {
            return err;
        }

        ESP_LOGI(TAG, "Found GPS at %lu baud, switching to %d",
                 (unsigned long)baud_rates[i], CONFIG_MT07_GPS_UART_BAUD);
        err = ubx_write(UBX_CLASS_CFG, UBX_CFG_VALSET, baud_valset, sizeof(baud_valset));
        if (err == ESP_OK) {
            err = uart_wait_tx_done(GPS_UART, pdMS_TO_TICKS(100));
        }
        if (err != ESP_OK) {
            return err;
        }
        // The baud change can disrupt its own ACK. Confirm it at the new baud.
        vTaskDelay(pdMS_TO_TICKS(100));
        return probe_uart_baud(baud_rates[0]);
    }
    return ESP_ERR_TIMEOUT;
}

/**
 * @brief Apply the selected navigation model and message rates in RAM and BBR.
 * @return ESP_OK after a matching VALSET ACK, or an error after bounded retries.
 */
static esp_err_t configure_m10(void) {
    const uint8_t valset[] = {
        0, UBX_LAYERS_RAM_BBR, 0, 0,
        0x01, 0x00, 0x21, 0x30, UBX_U16_BYTES(GPS_MEASUREMENT_MS), // CFG-RATE-MEAS.
        0x02, 0x00, 0x21, 0x30, 1, 0,   // CFG-RATE-NAV, one solution per measurement.
        // CFG-NAVSPG-DYNMODEL (4 Automotive, 0 Portable).
#ifdef CONFIG_MT07_GPS_DYNAMIC_MODEL_PORTABLE
        0x21, 0x00, 0x11, 0x20, 0,
#else
        0x21, 0x00, 0x11, 0x20, 4,
#endif
        0x07, 0x00, 0x91, 0x20, 1,      // CFG-MSGOUT-UBX_NAV_PVT_UART1, every solution.
        0x16, 0x00, 0x91, 0x20, CONFIG_MT07_GPS_NAV_SAT_DIVISOR, // CFG-MSGOUT-UBX_NAV_SAT_UART1.
        0x01, 0x00, 0x74, 0x10, 1,      // CFG-UART1OUTPROT-UBX enabled.
        0x02, 0x00, 0x74, 0x10, CONFIG_MT07_GPS_UBX_NMEA_OUTPUT, // CFG-UART1OUTPROT-NMEA.
    };
    esp_err_t err = connect_m10();
    if (err != ESP_OK) {
        return err;
    }
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        err = ubx_write(UBX_CLASS_CFG, UBX_CFG_VALSET, valset, sizeof(valset));
        if (err != ESP_OK) {
            return err;
        }
        err = wait_for_config_reply(UBX_CFG_VALSET, 0, pdMS_TO_TICKS(1000));
        if (err != ESP_ERR_TIMEOUT) {
            break;
        }
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "GPS confirmed %d baud, NAV-PVT at %d Hz, NAV-SAT divisor %d (0 = off)",
                 CONFIG_MT07_GPS_UART_BAUD, CONFIG_MT07_GPS_UPDATE_RATE_HZ,
                 CONFIG_MT07_GPS_NAV_SAT_DIVISOR);
    }
    return err;
}

/**
 * @brief Decode the fields used by the serial and BLE tests.
 * @param pvt Validated 92-byte payload.
 * @return Decoded sample.
 */
static gps_sample_t decode_nav_pvt(const uint8_t *pvt) {
    const uint8_t fix_type = pvt[20];
    bool position_valid = (pvt[21] & 1) && !(pvt[78] & 1) &&
                          fix_type >= CONFIG_MT07_GPS_MIN_FIX_TYPE && fix_type <= 4;
#if CONFIG_MT07_GPS_MIN_SATELLITES > 0
    position_valid = position_valid && pvt[23] >= CONFIG_MT07_GPS_MIN_SATELLITES;
#endif
    return (gps_sample_t) {
        .timestamp_ms = esp_log_timestamp(),
        .epoch_ms = ubx_le32(&pvt[0]),
        .north_mm_s = (int32_t)ubx_le32(&pvt[48]),
        .east_mm_s = (int32_t)ubx_le32(&pvt[52]),
        .speed_accuracy_mm_s = ubx_le32(&pvt[68]),
        .latitude_e7 = (int32_t)ubx_le32(&pvt[28]),
        .longitude_e7 = (int32_t)ubx_le32(&pvt[24]),
        .altitude_mm = (int32_t)ubx_le32(&pvt[36]),
        .speed_mm_s = (int32_t)ubx_le32(&pvt[60]),
        .fix_type = fix_type,
        .satellites = pvt[23],
        .position_valid = position_valid,
    };
}

/**
 * @brief Print fix status and valid position for the hardware test.
 * @param sample Decoded navigation sample.
 */
static void print_nav_pvt(const gps_sample_t *sample) {
    if (!sample->position_valid) {
        ESP_LOGI(TAG, "UBX-NAV-PVT fix_type=%u satellites=%u, waiting for a valid position",
                 sample->fix_type, sample->satellites);
        return;
    }

    ESP_LOGI(TAG, "UBX-NAV-PVT fix_type=%u satellites=%u lat=%.7f lon=%.7f "
                  "alt_msl=%.2f m speed=%.2f m/s",
             sample->fix_type, sample->satellites,
             sample->latitude_e7 * 1e-7, sample->longitude_e7 * 1e-7,
             sample->altitude_mm * 1e-3, sample->speed_mm_s * 1e-3);
}

/**
 * @brief Receive checksum-valid NAV-PVT messages until the test stops.
 * @param periodic True for receiver-driven output. False for polling.
 * @param stop_requested Optional callback that returns true to stop.
 * @param on_sample Callback for each reported navigation sample.
 * @return ESP_OK when stopped, or ESP_FAIL on a UART read or write error.
 */
static esp_err_t receive_nav_pvt(bool periodic, bool (*stop_requested)(void),
                                 void (*on_sample)(const gps_sample_t *)) {
    const TickType_t poll_interval = pdMS_TO_TICKS(CONFIG_MT07_GPS_POLL_INTERVAL_MS);
    const TickType_t silence_timeout = pdMS_TO_TICKS(CONFIG_MT07_GPS_RECONFIGURE_TIMEOUT_MS);
    TickType_t last_pvt = xTaskGetTickCount();
    TickType_t last_poll = last_pvt - poll_interval;
    TickType_t last_report = last_poll;
#ifdef CONFIG_MT07_DIAG_GPS_VERBOSE
    uint32_t last_stats_ms = 0;
#endif
    ubx_parser_t parser = {0};
    uint8_t bytes[128];
#ifdef CONFIG_MT07_GPS_PERSISTENT_PROFILE
    const bool persistent_profile = periodic;
#else
    const bool persistent_profile = false;
#endif
    bool configured = false;

    while (!stop_requested || !stop_requested()) {
        const TickType_t now = xTaskGetTickCount();
        if (!configured || now - last_pvt >= silence_timeout) {
            if (configured) {
                ESP_LOGW(TAG, "No valid UBX-NAV-PVT received. Check GPS power, pin order, and baud rate");
            }
            const esp_err_t err = persistent_profile ? configure_m10() : configure_nav_pvt(periodic);
            if (persistent_profile && (err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_RESPONSE)) {
                ESP_LOGW(TAG, "GPS boot configuration failed (%s), retrying", esp_err_to_name(err));
                configured = false;
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            if (err != ESP_OK) {
                return err;
            }
            configured = true;
            last_pvt = xTaskGetTickCount();
            parser.state = UBX_SYNC_1;
        }
        if (!periodic && now - last_poll >= poll_interval) {
            last_poll = now;
            const esp_err_t err = ubx_write(0x01, 0x07, NULL, 0);
            if (err != ESP_OK) {
                return err;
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
            if (!ubx_parse_byte(&parser, bytes[i])) {
                continue;
            }
            if (parser.message_class == 0x01 && parser.message_id == 0x07 &&
                parser.length == NAV_PVT_SIZE) {
                last_pvt = xTaskGetTickCount();
                if (periodic || last_pvt - last_report >= poll_interval) {
                    const gps_sample_t sample = decode_nav_pvt(parser.payload);
#ifdef CONFIG_MT07_DIAG_GPS_VERBOSE
                    if (periodic && sample.timestamp_ms - last_stats_ms >= CONFIG_MT07_DIAG_STATS_INTERVAL_MS) {
                        last_stats_ms = sample.timestamp_ms;
                        ESP_LOGI(TAG, "NAV-PVT fix=%u satellites=%u valid=%d speed error=%lu mm/s",
                                 sample.fix_type, sample.satellites, sample.position_valid,
                                 (unsigned long)sample.speed_accuracy_mm_s);
                    }
#endif
                    on_sample(&sample);
                    last_report = last_pvt;
                }
            } else if (periodic && parser.message_class == UBX_CLASS_ACK &&
                       parser.message_id == UBX_ACK_NAK && parser.length == 2 &&
                       parser.payload[0] == UBX_CLASS_CFG && parser.payload[1] == UBX_CFG_VALSET) {
                ESP_LOGW(TAG, "GPS rejected the UBX-CFG-VALSET request");
            }
        }
    }
    return ESP_OK;
}

/**
 * @brief Start the GPS UART and receive NAV-PVT until the test stops.
 * @param periodic Select receiver-driven output instead of polling.
 * @param stop_requested Optional callback that returns true to stop.
 * @param on_sample Callback for each reported navigation sample.
 * @return ESP_OK when stopped, or an ESP-IDF error.
 */
static esp_err_t run_nav_pvt(bool periodic, bool (*stop_requested)(void),
                             void (*on_sample)(const gps_sample_t *)) {
    if (CONFIG_MT07_PIN_GPS_TX < 0 || CONFIG_MT07_PIN_GPS_RX < 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
#if CONFIG_ESP_CONSOLE_UART
    if (GPS_UART == CONFIG_ESP_CONSOLE_UART_NUM) {
        ESP_LOGE(TAG, "GNSS UART conflicts with the ESP-IDF console");
        return ESP_ERR_INVALID_STATE;
    }
#endif
    if (periodic && CONFIG_MT07_GPS_UART_BAUD < (NAV_PVT_SIZE + 8) * 10 * CONFIG_MT07_GPS_UPDATE_RATE_HZ) {
        ESP_LOGE(TAG, "GPS baud is too low for the requested NAV-PVT rate");
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uart_config_t config = {
        .baud_rate = CONFIG_MT07_GPS_UART_BAUD,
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
    err = uart_set_pin(GPS_UART, CONFIG_MT07_PIN_GPS_TX, CONFIG_MT07_PIN_GPS_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        return err;
    }
    err = uart_driver_install(GPS_UART, CONFIG_MT07_GPS_UART_RX_BUFFER_BYTES, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGI(TAG, "FOXEER M10Q-250 GPS on UART%d, TX GPIO%d, RX GPIO%d, %d baud",
             GPS_UART, CONFIG_MT07_PIN_GPS_TX, CONFIG_MT07_PIN_GPS_RX, CONFIG_MT07_GPS_UART_BAUD);
    err = receive_nav_pvt(periodic, stop_requested, on_sample);
    const esp_err_t cleanup = uart_driver_delete(GPS_UART);
    if (cleanup != ESP_OK) {
        ESP_LOGW(TAG, "GPS UART cleanup failed (%s)", esp_err_to_name(cleanup));
    }
    return err;
}

esp_err_t gps_stream_samples(bool (*stop_requested)(void),
                             void (*on_sample)(const gps_sample_t *)) {
    return run_nav_pvt(true, stop_requested, on_sample);
}

esp_err_t gps_run_test(bool (*stop_requested)(void)) {
    return run_nav_pvt(false, stop_requested, print_nav_pvt);
}
