/* SPDX-License-Identifier: MIT */
#pragma once
#include "LoraOTAABI.h"
#include <string.h>

/* Fixed-point MHz parser: no floating point rounding, signs, NaN, exponent,
 * overflow, partial matches, or trailing junk. */
static inline bool lota_parse_command(const char *p, uint32_t *hz, uint32_t *seconds) {
    if (strncmp(p, "start loraota ", 14)) return false;
    p += 14;
    while (*p == ' ') ++p;
    uint32_t mhz = 0, fraction = 0, scale = 1000000, timeout = 0;
    unsigned digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (++digits > 3) return false;
        mhz = mhz * 10 + (uint32_t)(*p++ - '0');
    }
    if (!digits) return false;
    if (*p == '.') {
        ++p; digits = 0;
        while (*p >= '0' && *p <= '9') {
            if (++digits > 6) return false;
            scale /= 10; fraction += (uint32_t)(*p++ - '0') * scale;
        }
        if (!digits) return false;
    }
    if (*p != ' ') return false;
    while (*p == ' ') ++p;
    digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (++digits > 4) return false;
        timeout = timeout * 10 + (uint32_t)(*p++ - '0');
    }
    while (*p == ' ') ++p;
    uint32_t frequency = mhz * 1000000 + fraction;
    if (*p || !digits || frequency < LOTA_MIN_FREQ || frequency > LOTA_MAX_FREQ ||
        timeout < LOTA_MIN_TIMEOUT || timeout > LOTA_MAX_TIMEOUT) return false;
    *hz = frequency; *seconds = timeout;
    return true;
}
