# MultiDeck

**A firmware launcher for the RigDeck board: keep several firmware on a microSD card and pick one on the touch screen.**

![MultiDeck main screen](docs/img/screen-main.png)

MultiDeck runs on the **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B**. It sits in the board's
factory partition and:

- lists every `.bin` in the `firmware` folder of the microSD card as a tile (gold monogram, name, version);
- reads each file before touching flash: ESP32-P4 or another chip, chip revision, size, damaged or cut short;
- takes both kinds of file: an application image (`build/<project>.bin`) or a full-flash release image
  (`rigdeck-1.0.0.bin`, merged for address 0x0), from which it copies just the app;
- copies the one you pick into an app slot with a progress bar, checks it, and starts it;
- keeps the **last two firmware started** on the board: starting one of those again takes no copying, and
  works without the card;
- comes back **whenever power comes on**: unplug and plug in again, or tap RESET. A firmware that restarts
  itself (its own settings or update, a watchdog, a crash) keeps running. A firmware can also call
  `multideck_return()`;
- has a **web page over Wi-Fi** for putting firmware on the card from a phone or computer: drop `.bin` files on
  it (each is checked in the browser first), name them, delete them, start one, set the home network.

## Status

**Version 1.0.0.** Not yet run on hardware. Checked here:

- `sh test/build.sh`: the image reader against synthetic images (every padding case, cut-short, damaged, merged)
  and against RigDeck's real release files. For each image the SHA-256 is recomputed over the bytes MultiDeck
  would copy and matches the digest esptool stored, so offsets and lengths are right:
  `sh test/build.sh ../RigDeck/docs/stable/rigdeck.bin ../RigDeck/docs/firmware/rigdeck.bin`
- `LVGL=... sh test/ui_sim.sh`: the real touch interface on LVGL 9.5 on a PC, tapped through start-up, details,
  copying, a failed copy, wrong chip, no card and empty card, the Wi-Fi panel, a web upload appearing and a
  Start from the web page (screenshots in `test/out/ui/`).
- `python3 test/web_test.py rigdeck.bin wifi-chip.bin nano.bin`: the web page in Chrome against
  `test/web_mock.py` (a stand-in for the board's API): check, upload (byte-identical on the card), name file,
  rename, start, delete, Wi-Fi setting, phone width. Also checks `docs/fwcheck.js` matches `main/web/fwcheck.js`.
- Board code checked against ESP-IDF 6.1 headers. Built with `idf.py build`: not yet.

## Wi-Fi and the web page

The ESP32-P4 has no radio; Wi-Fi runs on the board's ESP32-C6 over SDIO (`esp_hosted`), exactly as in RigDeck.
`components/espressif__esp_hosted` is RigDeck's copy of esp_hosted 3.1.0 with its local patch for the C6
firmware these boards ship with (docs, tests and examples left out).

- **Hotspot:** always on, `MultiDeck-XXXXXX` (from the board's MAC address), page at **http://192.168.4.1**.
  Password: RigDeck's hotspot password when RigDeck is set up (`ft8ft8ft8` by default), else `multideck`.
- **Home network:** MultiDeck joins the one RigDeck uses (read from RigDeck's `settings.txt` on the shared
  `storage` partition, never written), or the one set on MultiDeck's own web page (kept in NVS, namespace
  `multideck`; "Hotspot only" there turns the home network off for MultiDeck only).
- The screen's header shows the address to open; the **Wi-Fi** button shows the hotspot name and password too.
- If the Wi-Fi chip does not answer, MultiDeck works on without Wi-Fi.

![The web page](docs/img/web-upload.png)

The page (`main/web/index.html`, `fwcheck.js`) is built into the firmware, so it works on the hotspot without
internet. Uploads go in 32 kB pieces with a CRC-32 each, as RigDeck's: on this board data can arrive damaged over
Wi-Fi although TCP accepted it (first hardware test: a phone upload had whole sectors holding bytes from 16 kB
earlier in the file). A damaged piece is sent again; each piece is read back from the card before the next; the
finished file (`firmware/.up-<name>`) is checked as a whole (layout and SHA-256) and only then renamed, so a
broken upload never shows up as a tile. A file that looks unreadable in the list is read again before it is
marked "can't start", and a copy whose card data does not hash right is read again (3 tries). The screen lists new files at once. There is no password on the page: anyone
on the hotspot or the home network can add or delete files on the card (not flash anything without a tap on
"Start").

**Board log:** MultiDeck keeps the last 128 kB of its console log in memory (`main/consolelog.c`, as RigDeck's
recent log); the page's **Download the log** button (`/log.txt`) saves it, no serial cable needed. When a copy
fails its check, MultiDeck logs why: the bytes read from the card are hashed on the way (a card read error is
caught before anything is selected), and after a failed check the flash is compared with the file block by block.

API (main/web.cpp): `GET /log.txt`, `GET /api/status`, `GET /api/state`, `POST /api/piece?name=&off=&total=&crc=` (32 kB pieces with CRC-32),
`/api/name?name=` (body: title line + description), `/api/delete?name=`, `/api/start?name=`, `/api/wifi` (form).

## Notes

**The screen flickers while the board is being flashed.** That is the board, not MultiDeck (RigDeck's flasher does
the same). The backlight is driven by GPIO 32 and is active-low (Waveshare's board support inverts the dimming
signal), so while the chip sits in USB download mode with no firmware running, nothing holds that pin and the
backlight comes on with no picture going to the panel; the flasher also resets the board a few times. It is
harmless and stops when the new firmware starts. Software cannot change it; only a hardware change (something
that keeps the backlight off while the chip is not driving the pin) would.

**How often can the board be flashed?** The firmware is kept in a 32 MB serial NOR flash chip. Chips of this kind
are rated for at least 100,000 erase cycles per sector, with 20 years of data retention (Winbond W25Q / Micron
MT25Q / Infineon S25FL data sheets; the exact chip on the board was not checked). One full flash erases each
block once, so daily reflashing would take centuries to wear it out. MultiDeck adds little: starting a firmware
already on the board rewrites one 4 kB sector of otadata (two sectors, used in turn), and copying a new firmware
rewrites its 4 MB slot once. Reading the microSD card does not wear it.

**Card access uses plain file calls (open / lseek / read / write), never stdio `FILE`.** Found on hardware with
ESP-IDF 6.1 (picolibc): through buffered `FILE` streams, data written to and read from the card went wrong at
fixed places (from +0x600 within 16 kB) while the same bytes through unbuffered reads were right. Wi-Fi
was not the cause: every upload piece arrived with its CRC-32 intact.

## Flash layout

The same as RigDeck's (`partitions.csv`), so RigDeck runs from MultiDeck unchanged and keeps its settings,
log and Wi-Fi chip image:

| Partition | Offset | Size | Use |
|---|---|---|---|
| nvs | 0x9000 | 24 kB | settings (shared by all firmware; MultiDeck never erases it) |
| factory | 0x10000 | 3 MB | **MultiDeck** |
| storage | 0x310000 | 2 MB | RigDeck's SPIFFS |
| c6fw | 0x600000 | 1.75 MB | RigDeck's Wi-Fi chip image |
| otadata | 0x7C0000 | 8 kB | which slot starts; blank = MultiDeck |
| ota_0 / ota_1 | 0x800000 / 0xC00000 | 4 MB each | the last two firmware started |

A firmware is matched to a slot by its SHA-256 (the digest esptool appends to every image), so if a firmware
replaces itself in a slot (RigDeck's own Wi-Fi update does), MultiDeck sees that and copies from the card
again when needed.

## Getting back to MultiDeck

`bootloader_components/multideck_boot_hook` adds a check to the bootloader: it looks at why the chip started.
After a power-on (which includes the board's RESET button, the chip's power-on reset) or a supply dip, it
blanks `otadata`, and the bootloader starts the factory app, MultiDeck. Nothing else is erased; otadata is only
erased when it is not blank already, so a power-on that would start MultiDeck anyway writes nothing.

Any other reset keeps the firmware that was running: a software restart (MultiDeck starting a firmware, a
firmware restarting itself after a settings change or its own update), a watchdog or a crash.

Settings in `idf.py menuconfig` > *MultiDeck start (bootloader)*: turn the power-on start off, or turn on the
older "hold BOOT just after a reset" check (off by default; it delays every start by its window).

Note: this needs MultiDeck's bootloader. Flashing a full-flash image of another firmware over USB replaces
the bootloader and partition table; put MultiDeck back with its flasher page afterwards.

### A "Back to MultiDeck" button in your own firmware

Copy `components/multideck_return` into your project's `components/`, then:

```c
#include "multideck_return.h"
if (multideck_present()) { /* show the button */ }
multideck_return();   // on tap: selects the factory partition (MultiDeck) and restarts
```

For RigDeck that is one button in Settings > Device next to "Restart".

## The microSD card

FAT32, folder `firmware` (change it in menuconfig > MultiDeck). Files starting with `.` or `_` are skipped
(macOS writes `._name.bin` files). Optional `Name.txt` next to `Name.bin`: first line = title on the tile,
next lines = description.

## Building

ESP-IDF 6.1, as RigDeck:

```
idf.py build
idf.py -p COM5 flash            # first time; or use the flasher page (docs/) after .\release.ps1
```

Or double-click `tools\update_flash.bat` (pull from GitHub, build, flash), as for RigDeck. See `tools/README.md`.

`sdkconfig.defaults` sets the target (esp32p4), 32 MB flash, PSRAM, LVGL and the partition table.
App rollback is **off** in MultiDeck's bootloader: with it on, firmware that never confirms itself (most
firmware) would be thrown out after its second reset.

`.\release.ps1` builds `build\multideck-<version>.bin` (address 0x0) and the flasher page files in `docs\`.
The flasher page writes MultiDeck plus a blank `otadata`, and ends before RigDeck's data partitions.

## Files

| | |
|---|---|
| `main/fwimage.c` | reads a .bin: app or merged image, app descriptor, segments, SHA-256 (plain C, tested on a PC) |
| `main/launcher.cpp` | card scan, slot matching, copy / check / start |
| `main/ui.cpp` | touch interface; `goldText` is RigDeck's gold renderer |
| `main/sdcard.c`, `display.c` | card and display set-up as in RigDeck |
| `main/net.cpp`, `main/web.cpp`, `main/web/` | Wi-Fi (hotspot + home network) and the web page |
| `components/espressif__esp_hosted` | Wi-Fi chip driver: RigDeck's patched esp_hosted 3.1.0 |
| `main/logo_font.c` | Audiowide subset (as RigDeck) |
| `bootloader_components/multideck_boot_hook` | power-on starts MultiDeck (bootloader) |
| `components/multideck_return` | for other firmware: return to MultiDeck |
| `test/` | image reader test, PC preview of the interface |
| `tools/` | Windows helpers as in RigDeck: update & flash, release, serial log capture |

## Licence

MIT (LICENSE). Audiowide font by Astigmatic, SIL Open Font License 1.1 (`logo/OFL.txt`). See THIRD_PARTY.md.
