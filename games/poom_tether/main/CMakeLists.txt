idf_component_register(
    SRCS "tether_main.c" "tether_game.c" "tether_draw.c"
    INCLUDE_DIRS "."
    REQUIRES board i2c buzzer oled esp_wifi esp_netif esp_event nvs_flash esp_driver_gpio esp_timer heap poom_arduboy_display
)
