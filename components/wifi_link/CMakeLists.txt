idf_component_register(SRCS "wifi_link.c" "sdmmc_share.c" INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_netif esp_event esp_wifi esp_wifi_remote esp_hosted nvs_flash lwip sdmmc
                  esp_driver_sdmmc esp_timer freertos log)
# The microSD card and the wireless chip share one SDMMC controller (sdmmc_share.c).
foreach(fn sdmmc_host_init sdmmc_host_deinit sdmmc_host_init_slot sdmmc_card_init sdmmc_get_status sdmmc_read_sectors
        sdmmc_write_sectors sdmmc_erase_sectors sdmmc_io_read_byte sdmmc_io_write_byte sdmmc_io_read_bytes
        sdmmc_io_write_bytes sdmmc_io_read_blocks sdmmc_io_write_blocks sdmmc_io_get_cis_data hosted_sdio_card_init)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${fn}")
endforeach()
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u __wrap_sdmmc_host_init" "-u __wrap_hosted_sdio_card_init")
