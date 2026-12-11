// The board's console log, kept for the web page (as RigDeck's "recent log"): everything MultiDeck prints
// with ESP_LOG also goes into the last 128 kB of text in PSRAM, overwritten from the oldest end. The web
// page downloads it from /log.txt, so a log can be had without a serial cable.
// (The bootloader's lines come before MultiDeck runs and are not in it.)
#include "consolelog.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#define RECENT (128 * 1024)
static char *s_buf;
static size_t s_head;                                  // bytes ever written (position mod RECENT)
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_prev;

static int tee(const char *fmt, va_list ap)
{
    va_list ap2;
    va_copy(ap2, ap);
    int r = s_prev ? s_prev(fmt, ap) : vprintf(fmt, ap);
    char line[256];
    int n = vsnprintf(line, sizeof line, fmt, ap2);
    va_end(ap2);
    if (n > (int)sizeof line - 1) {                     // a long line is cut, and still ends with a newline
        n = sizeof line - 1;
        line[n - 1] = '\n';
    }
    if (n > 0 && s_buf) {
        portENTER_CRITICAL_SAFE(&s_mux);
        for (int i = 0; i < n; i++) s_buf[(s_head + i) % RECENT] = line[i];
        s_head += n;
        portEXIT_CRITICAL_SAFE(&s_mux);
    }
    return r;
}

void consolelog_start(void)
{
    if (s_buf) return;
    s_buf = heap_caps_malloc(RECENT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_buf) return;
    s_prev = esp_log_set_vprintf(tee);
}

size_t consolelog_copy(char *out, size_t max)
{
    if (!s_buf || !max) return 0;
    portENTER_CRITICAL_SAFE(&s_mux);
    size_t have = s_head < RECENT ? s_head : RECENT;
    if (have > max) have = max;
    size_t from = (s_head - have) % RECENT;
    size_t first = RECENT - from < have ? RECENT - from : have;   // up to the end of the ring, then from its start
    memcpy(out, s_buf + from, first);
    memcpy(out + first, s_buf, have - first);
    portEXIT_CRITICAL_SAFE(&s_mux);
    return have;
}
