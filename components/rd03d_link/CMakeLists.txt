idf_component_register(
    SRCS "rd03d_proto.c" "rd03d_link.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_wifi poom_wifi_ctrl
)
