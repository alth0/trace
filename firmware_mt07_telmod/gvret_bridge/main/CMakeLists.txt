idf_component_register(SRCS "bridge.c" "transport.c"
    PRIV_REQUIRES esp_driver_twai esp_driver_usb_serial_jtag esp_event esp_netif
                  esp_timer esp_wifi lwip nvs_flash)
