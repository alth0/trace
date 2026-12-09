/**
 * @file transport.c
 * @brief Native USB serial and Wi-Fi TCP implementations of the GVRET transport.
 */
#include "transport.h"

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#ifdef CONFIG_MT07_WIRELESS_GVRET_TRANSPORT_WIFI

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"

/** Log tag for the Wi-Fi and TCP transport. */
static const char *TAG = "GVRET_TCP";
/** Socket listening for new GVRET clients. */
static int listener = -1;
/** Current client socket, or -1 when disconnected. */
static int client = -1;

/**
 * @brief Close the client socket and leave the listener ready for the next client.
 */
static void close_client(void)
{
    close(client);
    client = -1;
}

/**
 * @brief Start the WPA2 access point using the settings from Kconfig.
 */
static void start_access_point(void)
{
    const char ssid[] = CONFIG_MT07_WIRELESS_GVRET_SSID;
    const char password[] = CONFIG_MT07_WIRELESS_GVRET_PASSWORD;
    wifi_config_t config = {
        .ap = {
            .channel = CONFIG_MT07_WIRELESS_GVRET_CHANNEL,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .max_connection = 1,
        },
    };

    if (sizeof(ssid) <= 1 || sizeof(ssid) - 1 > sizeof(config.ap.ssid) ||
        sizeof(password) < 9 || sizeof(password) > sizeof(config.ap.password)) {
        ESP_LOGE(TAG, "Configure an SSID of 1 to 32 bytes and a WPA2 password of 8 to 63 bytes");
        ESP_ERROR_CHECK(ESP_ERR_INVALID_ARG);
    }

    memcpy(config.ap.ssid, ssid, sizeof(ssid) - 1);
    config.ap.ssid_len = sizeof(ssid) - 1;
    memcpy(config.ap.password, password, sizeof(password));

    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_ap();
    ESP_ERROR_CHECK(netif ? ESP_OK : ESP_ERR_NO_MEM);

    const wifi_init_config_t wifi = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    ESP_ERROR_CHECK(esp_wifi_start());

    esp_netif_ip_info_t address;
    ESP_ERROR_CHECK(esp_netif_get_ip_info(netif, &address));
    ESP_LOGI(TAG, "GVRET TCP listening on " IPSTR ":%d", IP2STR(&address.ip), CONFIG_MT07_WIRELESS_GVRET_TCP_PORT);
}

void gvret_transport_init(void)
{
    start_access_point();

    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ESP_ERROR_CHECK(listener >= 0 ? ESP_OK : ESP_FAIL);
    const int reuse = 1;
    const struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(CONFIG_MT07_WIRELESS_GVRET_TCP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0 ||
        bind(listener, (const struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(listener, 1) < 0 || fcntl(listener, F_SETFL, O_NONBLOCK) < 0) {
        ESP_LOGE(TAG, "Cannot start listener (errno %d)", errno);
        ESP_ERROR_CHECK(ESP_FAIL);
    }
}

int gvret_transport_read(uint8_t *buffer, size_t capacity)
{
    if (client < 0) {
        client = accept(listener, NULL, NULL);
        if (client >= 0) {
            const int enabled = 1;
            const int keepalive_idle = 5;
            const int keepalive_interval = 2;
            const int keepalive_count = 3;
            const struct timeval timeout = {.tv_usec = 100000};
            if (fcntl(client, F_SETFL, 0) < 0 ||
                setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled)) < 0 ||
                setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) < 0 ||
                setsockopt(client, SOL_SOCKET, SO_KEEPALIVE, &enabled, sizeof(enabled)) < 0 ||
                setsockopt(client, IPPROTO_TCP, TCP_KEEPIDLE, &keepalive_idle, sizeof(keepalive_idle)) < 0 ||
                setsockopt(client, IPPROTO_TCP, TCP_KEEPINTVL, &keepalive_interval, sizeof(keepalive_interval)) < 0 ||
                setsockopt(client, IPPROTO_TCP, TCP_KEEPCNT, &keepalive_count, sizeof(keepalive_count)) < 0) {
                close_client();
            }
        }
        // Every accepted session starts with fresh parser and streaming state.
        return -1;
    }

    int length = recv(client, buffer, capacity, MSG_DONTWAIT);
    if (length > 0) {
        return length;
    }
    if (length < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
        return 0;
    }
    close_client();
    return -1;
}

void gvret_transport_write(const uint8_t *buffer, size_t length)
{
    while (client >= 0 && length > 0) {
        int sent = send(client, buffer, length, 0);
        if (sent <= 0) {
            // Close on timeout or error so a partial GVRET packet cannot
            // corrupt the next session.
            close_client();
            return;
        }
        buffer += sent;
        length -= (size_t)sent;
    }
}

#else

#include "driver/usb_serial_jtag.h"

void gvret_transport_init(void)
{
    usb_serial_jtag_driver_config_t usb = {
        .tx_buffer_size = 4096,
        .rx_buffer_size = 1024,
    };
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
}

int gvret_transport_read(uint8_t *buffer, size_t capacity)
{
    if (!usb_serial_jtag_is_connected()) {
        return -1;
    }
    return usb_serial_jtag_read_bytes(buffer, capacity, 0);
}

void gvret_transport_write(const uint8_t *buffer, size_t length)
{
    if (usb_serial_jtag_is_connected()) {
        usb_serial_jtag_write_bytes(buffer, length, pdMS_TO_TICKS(20));
    }
}

#endif
