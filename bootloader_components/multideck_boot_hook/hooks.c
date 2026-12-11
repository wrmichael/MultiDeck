// MultiDeck's bootloader addition: after power comes on, start MultiDeck.
//
// Power on (plugging in, a power switch) and the board's RESET button (the chip's power-on reset) start
// MultiDeck. A firmware that restarts itself (a settings change, its own update, a watchdog, a crash)
// keeps running: those are software / watchdog resets, so nothing is changed. MultiDeck starts a firmware
// with a software restart too, so that firmware does start.
//
// "Start MultiDeck" = erase otadata: with otadata blank the bootloader starts the factory app, which is
// MultiDeck. Nothing else is touched (the slots keep their firmware, NVS keeps everyone's settings), so a
// firmware picked again in MultiDeck starts straight from its slot. otadata is only erased when it is not
// blank already, so a power-on with MultiDeck already selected writes nothing to flash.
//
// Optional (off by default): the BOOT button (GPIO 35) held shortly after any reset does the same. BOOT is
// the download-mode strapping pin, so it must be pressed after RESET is released.
#include <stdbool.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "soc/reset_reasons.h"
#include "bootloader_common.h"
#include "bootloader_flash_priv.h"
#include "esp_flash_partitions.h"

#ifndef CONFIG_MULTIDECK_START_ON_POWER_ON
#define CONFIG_MULTIDECK_START_ON_POWER_ON 1
#endif
#ifndef CONFIG_MULTIDECK_RETURN_GPIO
#define CONFIG_MULTIDECK_RETURN_GPIO 35
#endif
#ifndef CONFIG_MULTIDECK_RETURN_WINDOW_MS
#define CONFIG_MULTIDECK_RETURN_WINDOW_MS 0
#endif

static const char *TAG = "multideck";

void bootloader_hooks_include(void) {}

// Power came on (or the RESET button, or the supply dipped): as opposed to a firmware restarting itself.
static bool powered_on(soc_reset_reason_t r)
{
    switch (r) {
    case RESET_REASON_CHIP_POWER_ON:                    // power on, and the RESET (CHIP_PU) button
    case RESET_REASON_SYS_BROWN_OUT:                    // supply too low
    case RESET_REASON_CORE_PWR_GLITCH:
    case RESET_REASON_SYS_PSDET:
        return true;
    default:
        return false;
    }
}

// Is otadata blank already (MultiDeck selected)? Looks at the 32-byte entries at the start of its two sectors.
static bool otadata_blank(void)
{
    const esp_partition_info_t *pt = bootloader_mmap(ESP_PARTITION_TABLE_OFFSET, ESP_PARTITION_TABLE_MAX_LEN);
    if (!pt) return false;
    uint32_t off = 0;
    for (int i = 0; i < (int)ESP_PARTITION_TABLE_MAX_ENTRIES; i++) {
        if (pt[i].magic != ESP_PARTITION_MAGIC) break;
        if (pt[i].type == PART_TYPE_DATA && pt[i].subtype == PART_SUBTYPE_DATA_OTA) { off = pt[i].pos.offset; break; }
    }
    bootloader_munmap(pt);
    if (!off) return false;
    for (int s = 0; s < 2; s++) {
        uint32_t e[8];
        if (bootloader_flash_read(off + s * 0x1000, e, sizeof e, false) != ESP_OK) return false;
        for (int i = 0; i < 8; i++)
            if (e[i] != 0xFFFFFFFF) return false;
    }
    return true;
}

static void start_multideck(const char *why)
{
    if (otadata_blank()) {
        ESP_LOGW(TAG, "%s: MultiDeck (already selected)", why);
        return;
    }
    ESP_LOGW(TAG, "%s: back to MultiDeck (otadata cleared)", why);   // W: shown at the WARN log level
    if (!bootloader_common_erase_part_type_data("", true)) ESP_LOGE(TAG, "could not clear otadata");
}

void bootloader_after_init(void)
{
    soc_reset_reason_t r = esp_rom_get_reset_reason(0);
    if (CONFIG_MULTIDECK_START_ON_POWER_ON && powered_on(r)) {
        start_multideck("power on");
        return;
    }
    if (CONFIG_MULTIDECK_RETURN_WINDOW_MS <= 0) return;
    // BOOT held for 30 ms within the window (pressed = low, internal pull-up)
    int held = 0;
    for (int t = 0; t < CONFIG_MULTIDECK_RETURN_WINDOW_MS; t++) {
        bool down = bootloader_common_check_long_hold_gpio_level(CONFIG_MULTIDECK_RETURN_GPIO, 0, false) == GPIO_LONG_HOLD;
        held = down ? held + 1 : 0;
        if (held >= 30) break;
        esp_rom_delay_us(1000);
    }
    if (held >= 30) start_multideck("BOOT held");
}
