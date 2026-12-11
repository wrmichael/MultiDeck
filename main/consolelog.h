#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define CONSOLELOG_SIZE (128 * 1024)
// First thing at start-up: keep a copy of the console log in memory (consolelog.c).
void consolelog_start(void);
// The newest log text, oldest line first, up to max bytes. Returns the length.
size_t consolelog_copy(char *out, size_t max);
#ifdef __cplusplus
}
#endif
