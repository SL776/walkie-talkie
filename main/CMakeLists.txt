idf_component_register(
    SRCS "main.c"
         "walkie_app.c"
         "walkie_proto.c"
         "walkie_link.c"
         "radio_prep.c"
    INCLUDE_DIRS "."
    REQUIRES bsp esp_event esp_hw_support esp_netif esp_timer esp_wifi nvs_flash lwip
)
