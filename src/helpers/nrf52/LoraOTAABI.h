/* SPDX-License-Identifier: MIT
 * Shared by the bootloader, MeshCore, and host tests. Keep both copies identical.
 */
#ifndef LOTA_ABI_H
#define LOTA_ABI_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LOTA_ABI                 1u
#define LOTA_MAGIC               0x3141544cu /* LTA1 */
#define LOTA_CAPS_MAGIC          0x3143504cu /* LPC1 */
#define LOTA_REQUEST_MAGIC       0xd0u
#define LOTA_MAILBOX_ADDRESS     0x2003ff80u
#define LOTA_CAPS_ADDRESS        0x000fd7c0u
#define LOTA_METADATA_ADDRESS    0x000ff080u
/* XIAO / SenseCAP Solar use S140 7.3.0; RAK targets retain S140 6.1.1. */
#if defined(XIAO_NRF52) || defined(SENSECAP_SOLAR) || (defined(LOTA_BOARD_ID) && LOTA_BOARD_ID == 52840)
#define LOTA_APP_START           0x00027000u
#else
#define LOTA_APP_START           0x00026000u
#endif
/* Preserve both ExtraFS (0xd4000..0xed000) and InternalFS. */
#define LOTA_APP_END             0x000d4000u
#define LOTA_MIN_FREQ            863000000u
#define LOTA_MAX_FREQ            928000000u
#define LOTA_MIN_TIMEOUT         10u
#define LOTA_MAX_TIMEOUT         3600u
#define LOTA_KEY_SIZE            16u
#define LOTA_WATCHDOG_SECONDS    60u
#define LOTA_APP_MARKER          {'M','e','s','h','C','o','r','e','L','o','R','a','O','T','A','1'}

typedef struct {
    uint32_t magic, abi, board, frequency_hz, idle_seconds;
    uint8_t key[LOTA_KEY_SIZE];
    uint32_t crc;
} lota_request_t;

typedef struct {
    uint32_t magic, abi, board, app_start, app_end, mailbox, metadata, reserved;
} lota_caps_t;

typedef struct {
    char magic[16];
    uint32_t abi, board, app_start, reserved;
} lota_app_marker_t;

/* CRC covers only the immutable fields through image_sha256. Flash state words
 * are monotonic: erased (0xffffffff) -> committed (0). Never erase to confirm.
 */
typedef struct {
    lota_request_t request;
    uint32_t image_size;
    uint8_t image_sha256[32];
    uint32_t crc;
    uint32_t complete, trial_started, confirmed;
} lota_metadata_t;

static inline uint32_t lota_crc32(const void *data, size_t length) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xffffffffu;
    while (length--) {
        crc ^= *p++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static inline bool lota_request_valid(const lota_request_t *r, uint32_t board) {
    uint8_t any = 0;
    for (unsigned i = 0; i < LOTA_KEY_SIZE; ++i) any |= r->key[i];
    return r->magic == LOTA_MAGIC && r->abi == LOTA_ABI && r->board == board &&
           r->frequency_hz >= LOTA_MIN_FREQ && r->frequency_hz <= LOTA_MAX_FREQ &&
           r->idle_seconds >= LOTA_MIN_TIMEOUT && r->idle_seconds <= LOTA_MAX_TIMEOUT &&
           any && r->crc == lota_crc32(r, offsetof(lota_request_t, crc));
}

static inline bool lota_metadata_valid(const lota_metadata_t *m, uint32_t board) {
    return lota_request_valid(&m->request, board) && m->image_size >= 8 &&
           m->image_size <= LOTA_APP_END - LOTA_APP_START &&
           m->crc == lota_crc32(m, offsetof(lota_metadata_t, crc));
}
#endif
