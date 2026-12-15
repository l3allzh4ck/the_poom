idf_component_register(
    SRCS "espnow_test.c"
    INCLUDE_DIRS "."
    REQUIRES board esp_wifi esp_netif esp_event nvs_flash esp_driver_gpio esp_timer heap poom_arduboy_display
)
