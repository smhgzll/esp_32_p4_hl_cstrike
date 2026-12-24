idf_component_register(SRCS "waveshare_lcd7b.c" INCLUDE_DIRS "include"
    REQUIRES esp_lcd
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_hw_support esp_mm)
