idf_component_register(
    SRCS "now_protocol.c"
    INCLUDE_DIRS "include"
    REQUIRES 
        esp_wifi
        esp_event
        esp_netif
        esp_timer
        nvs_flash
        driver
        structure_types
        data_serialize
        util
        message_handler
        gpio_handler
)
