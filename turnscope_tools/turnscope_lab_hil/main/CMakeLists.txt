idf_component_register(SRCS "main.c" "hil_model.c"
    PRIV_REQUIRES can_twai esp_driver_usb_serial_jtag esp_timer turnscope_config)
