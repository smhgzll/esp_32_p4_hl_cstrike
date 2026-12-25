idf_component_register(SRCS "waveshare_p4_sd.c" INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_sdmmc esp_timer fatfs vfs)
