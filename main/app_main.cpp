// MultiDeck: firmware launcher for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B.
// Lives in the factory partition. Shows the firmware on the microSD card; the one picked is copied
// into an app slot (unless it is already there) and started. MultiDeck comes back when BOOT is held
// after a reset (bootloader_components/multideck_boot_hook) or when a firmware asks for it
// (components/multideck_return). Over Wi-Fi, its web page puts firmware on the card (net.cpp, web.cpp).
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "nvs_flash.h"
#include "consolelog.h"
#include "launcher.h"
#include "net.h"
#include "ui.h"

static const char* TAG = "multideck";

// LVGL's memory functions are MultiDeck's own (lv_mem_psram.c, LVGL in PSRAM). Nothing in main calls
// them, so without this reference the linker drops that file before LVGL asks for them (as in RigDeck).
extern "C" void* lv_malloc_core(size_t size);
void* volatile g_keepLvMem = (void*)&lv_malloc_core;

extern "C" void app_main(void) {
    consolelog_start();                                 // the log for the web page's /log.txt
    // The NVS partition is shared with every firmware started from here. MultiDeck never erases it:
    // if it cannot be opened, MultiDeck just does not remember the last firmware.
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) ESP_LOGW(TAG, "settings not available (%s); continuing without them", esp_err_to_name(err));
    ESP_LOGI(TAG, "MultiDeck %s", md::fwVersion().c_str());
    if (!display_start()) ESP_LOGE(TAG, "no display: nothing to show");
    // Wi-Fi and the web page for putting firmware on the card. Without Wi-Fi MultiDeck works as before.
    if (net_start()) web_start();
}
