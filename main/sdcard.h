#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SDCARD_MOUNT "/sdcard"
// Mounts (or re-mounts) the card. true = mounted; info: what the card is, or why there is none.
bool sdcard_mount(char *info, size_t n);
// Mounted now? info: as sdcard_mount gave it.
bool sdcard_mounted(char *info, size_t n);
// Size and free space of the card's file system (0 when there is no card).
void sdcard_space(uint64_t *total, uint64_t *freeb);
#ifdef __cplusplus
}
#endif
