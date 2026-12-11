# MultiDeck — notes for Claude Code

A firmware launcher for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (1024×600), the same board as
RigDeck (github.com/wrmichael/RigDeck). It lists `.bin` files on the microSD card, copies the chosen one
into an OTA slot and restarts into it. Switching the power off and on brings MultiDeck back.
README.md has the user-facing description; this file covers how to work on the code.

## Environment (Windows PC, C:\MultiDeck)

- ESP-IDF 6.1 in `C:\Espressif`. Start Claude Code from the ESP-IDF PowerShell (`start.bat`), or prefix
  commands with `. 'C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1';`.
- Build: `powershell -ExecutionPolicy Bypass -File tools\sync_config.ps1` and then `idf.py build`.
  sync_config deletes `sdkconfig` when `sdkconfig.defaults` is newer. Without it, changed defaults are ignored.
- Flash: `idf.py flash`. The board's USB-C serial port is a CH343. Close any running `idf.py monitor` first.
- Serial log: `tools\capture.bat [COMx] [seconds]` restarts the board and writes `tools\monitor.log`.
  `tools\capture_live.bat` records without restarting.
- The board's own log is also at `http://<board>/log.txt` (hotspot `MultiDeck-XXXXXX`, 192.168.4.1).
- Ask the user before flashing. Someone may be using the board.

**Do not run `tools\update_flash.bat` or `tools\release.bat` while there are uncommitted changes.**
Both run `git checkout -- .` and `git pull`, which throw away local edits. Commit first, or call `idf.py`
directly as described above.

## Releasing

1. Bump `version.txt`.
2. Run `powershell -ExecutionPolicy Bypass -File release.ps1`. It builds and writes `docs\firmware\multideck.bin`,
   `otadata.bin` and `manifest.json`, and copies `main\web\fwcheck.js` to `docs\fwcheck.js`.
3. `git add docs version.txt`, commit "Release X.Y.Z", push.

The flasher page is https://wrmichael.github.io/MultiDeck/ (GitHub Pages from `main` / `docs`).

## Hard-won rules — do not undo these

- **SD card I/O uses POSIX `open/lseek/read/write/fsync` only. Never stdio `FILE*`** (fopen/fread/fwrite/fseek).
  picolibc's buffered streams corrupted reads and writes on the FAT card (at +0x600 and 16 kB+0x600). Good
  files then looked "cut short", and uploads came out damaged. This took several releases to find.
- **Never erase NVS.** NVS is shared with every firmware started from MultiDeck (RigDeck keeps its settings
  there). `nvs_flash_init()` errors are logged, not fixed by erasing. MultiDeck's own keys are in namespace `multideck`.
- **The bootloader must fit 0x6000 bytes** (it sits at 0x2000, the partition table at 0x8000). That is why
  `CONFIG_BOOTLOADER_LOG_LEVEL_WARN=y`. Check the bootloader size after touching bootloader options or
  `bootloader_components/`.
- **`main/web/fwcheck.js` and `docs/fwcheck.js` must be identical.** release.ps1 copies the file, and
  `test/web_test.py` checks it.
- The partition table (`partitions.csv`) matches RigDeck's `partitions_p4.csv` exactly. Do not change it,
  because RigDeck images and their data partitions depend on it.
- Merged images start with 0xFF (the bootloader is at 0x2000). Detect them by the partition table magic 0x50AA
  at 0x8000, not by 0xE9 at offset 0.
- `components/espressif__esp_hosted` is RigDeck's locally patched copy. Leave it alone.
- `app_main.cpp` keeps `lv_malloc_core` referenced (`g_keepLvMem`), as RigDeck does. Without it the link
  fails (undefined lv_mem_init / lv_malloc_core).
- The SD card (SDMMC slot 0) and the Wi-Fi chip (ESP32-C6, slot 1) share the SDMMC controller.
- Screen flicker during USB flashing cannot be fixed in software. ROM download mode leaves the active-low
  backlight pin (GPIO32) floating.

## Layout

| | |
|---|---|
| `main/app_main.cpp` | start-up: console log ring, NVS, display, Wi-Fi + web server |
| `main/launcher.cpp` | card scan, checks before starting, copy to OTA slot (slots act as a cache keyed by SHA-256), restart |
| `main/fwimage.c` | firmware image inspector (plain and merged images), software SHA-256 |
| `main/ui.cpp` | LVGL interface: splash, tiles, detail dialog, progress, Wi-Fi panel, idle-colour overlay |
| `main/net.cpp`, `main/web.cpp` | hotspot / home network; web page and API (piece-wise uploads with CRC-32, log, start, idle colour) |
| `main/web/index.html`, `fwcheck.js` | the board's web page (embedded) |
| `main/sdcard.c`, `display.c`, `consolelog.c` | card mount, BSP display start, log ring buffer in PSRAM |
| `bootloader_components/multideck_boot_hook` | on power-on, erases otadata so MultiDeck (factory) starts |
| `components/multideck_return` | small component other firmware can use to return to MultiDeck |
| `docs/` | flasher page and released binaries |
| `test/` | host tests (see below) |

## Tests (Linux / WSL / Git Bash with gcc)

- `sh test/build.sh [image.bin ...]`: host test of fwimage.c. Pass real RigDeck .bin files if available.
- `LVGL=/path/to/lvgl-v9.5.0 sh test/ui_sim.sh`: runs the UI on the desktop with tap tests and screenshots.
- `python3 test/web_test.py rigdeck.bin`: drives the web page in Chrome (Playwright) against `test/web_mock.py`.

## Style

Keep log lines and on-screen text in plain words. The user reads both on the board.
