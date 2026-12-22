idf_component_register(
    SRCS "poom_cyberlab.c" "cl_world.c" "cl_cmd.c" "cl_text.c" "cl_ui.c" "cl_gfx.c" "cl_fx.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES button_driver poom_arduboy_display poom_sbus esp_hw_support esp_timer
                  board i2c ws2812 esp_driver_ledc esp_driver_gpio nvs_flash
)
