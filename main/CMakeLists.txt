idf_component_register(
    SRCS "app_main.cpp" "launcher.cpp" "fwimage.c" "sdcard.c" "display.c" "ui.cpp" "logo_font.c" "lv_mem_psram.c"
         "net.cpp" "web.cpp" "consolelog.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES fatfs sdmmc esp_driver_sdmmc esp_partition app_update esp_app_format bootloader_support
                  nvs_flash esp_timer efuse spi_flash esp_wifi esp_netif esp_event esp_http_server spiffs
    # The web page (main/web): served by web.cpp. fwcheck.js is shared with the flasher page (docs/).
    EMBED_FILES "web/index.html" "web/fwcheck.js")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
