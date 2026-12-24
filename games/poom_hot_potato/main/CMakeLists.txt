idf_component_register(
    SRCS "hp_main.c" "hp_game.c" "hp_draw.c"
    INCLUDE_DIRS "."
    REQUIRES board i2c buzzer ws2812 oled esp_wifi esp_netif esp_event nvs_flash esp_driver_gpio esp_timer heap poom_arduboy_display
)
