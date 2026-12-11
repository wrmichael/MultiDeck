# Requirements as Espressif's examples/custom_bootloader/bootloader_multiboot (which also reads flash with
# bootloader_flash_priv.h, and that needs spi_flash's headers).
idf_component_register(SRCS "hooks.c"
                       PRIV_REQUIRES bootloader bootloader_support spi_flash esp_app_format esp_rom log)
# The bootloader hooks are weak symbols: this keeps hooks.c in the bootloader link.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u bootloader_hooks_include")
