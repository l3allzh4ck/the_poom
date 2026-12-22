idf_component_register(
    SRCS "poom_cyberlab.c" "lab.c" "notebook.c" "cases.c" "glossary.c" "red.c" "red_ui.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES button_driver poom_arduboy_display poom_sbus esp_hw_support esp_timer
)
