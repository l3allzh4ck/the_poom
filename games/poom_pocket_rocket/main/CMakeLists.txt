idf_component_register(
    SRCS "pr_hw.c" "pr_glue.cpp" "jay/game.cpp"
    INCLUDE_DIRS "shim"
    PRIV_INCLUDE_DIRS "." "jay"
    EMBED_FILES "jay/fxdata/fxdata.bin"
    REQUIRES board i2c oled poom_arduboy_display nvs_flash esp_driver_gpio esp_timer heap
)

# Jay's game was written for the Arduboy (AVR), where a plain `char` is signed.
# On the POOM (RISC-V) it is unsigned, so ask the compiler for signed chars.
# The game is kept as Jay wrote it, so its warnings are not turned into errors.
set_source_files_properties("jay/game.cpp" PROPERTIES COMPILE_OPTIONS "-fsigned-char;-w")
