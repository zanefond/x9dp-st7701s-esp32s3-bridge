idf_component_register(
    SRCS
        "main.c"
        "st7701s.c"
        "display.c"
        "canvas.c"
        "font.c"
        "font_builtin.c"
        "host_link.c"
        "bridge.c"
        "backlight.c"
        "console.c"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_driver_pcnt esp_driver_ledc
             esp_partition nvs_flash esp_timer
)
