# Third-party parts

- **Audiowide** font by Astigmatic (Brian J. Bonislawsky), SIL Open Font License 1.1 (`logo/OFL.txt`).
  `main/logo_font.c` holds a subset (space, `-`, `/`, 0-9, A-Z, a-z), as in RigDeck.
- **LVGL** 9.5 (MIT), fetched by the ESP-IDF component manager.
- **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B board support** 3.0.1 (Apache-2.0), fetched by the component manager.
- **ESP-IDF** 6.1 (Apache-2.0).
- **esp_hosted** 3.1.0 (Apache-2.0), `components/espressif__esp_hosted`: RigDeck's copy with its local patch
  (search for "IC7100-FT8 local patch"); docs, tests and examples (except common_components) left out.
- **esp_wifi_remote** 1.6.5 (Apache-2.0), fetched by the component manager.
- **ESP Web Tools** (Apache-2.0), loaded by the flasher page from unpkg.
