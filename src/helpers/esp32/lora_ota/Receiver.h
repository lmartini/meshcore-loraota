/* SPDX-License-Identifier: MIT */
#ifndef LOTA_RECEIVER_H
#define LOTA_RECEIVER_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define LOTA_KEY_SIZE 16u
#define LOTA_ABI 1u
#include "Link.h"

#define LOTA_CHUNK 224u
#define LOTA_HEADER 12u
#define LOTA_TAG 16u
#define LOTA_FRAME_MAX (LOTA_HEADER + LOTA_CHUNK + LOTA_TAG)
enum { LOTA_BEGIN = 1, LOTA_DATA = 2, LOTA_END = 3, LOTA_STATUS = 4, LOTA_CONFIG = 5, LOTA_CONFIG_FSK = 6, LOTA_CONFIG_ACK = 0x82, LOTA_ACK = 0x80 };
enum { LOTA_READY = 0, LOTA_WRITTEN = 1, LOTA_DONE = 2,
       LOTA_BAD_STATE = 3, LOTA_BAD_IMAGE = 4, LOTA_IO_ERROR = 5 };

typedef struct { uint32_t board, app_start, size; uint8_t sha256[32]; } lota_manifest_t;
typedef struct {
    bool (*begin)(void *, const lota_manifest_t *);
    bool (*write)(void *, uint32_t offset, const uint8_t *, size_t);
    bool (*matches)(void *, uint32_t offset, const uint8_t *, size_t);
    bool (*finish)(void *, const lota_manifest_t *);
} lota_storage_t;

typedef struct {
    uint8_t key[LOTA_KEY_SIZE];
    uint32_t board, transfer, next;
    lota_manifest_t manifest;
    uint32_t config_id;
    uint8_t sf,bw,cr, fsk_bw,fsk_shape;
    uint32_t fsk_br,fsk_dev;
    bool fsk;
    bool config_pending;
    bool have_manifest, started, writing, done, failed;
    lota_storage_t storage;
    void *context;
} lota_receiver_t;

uint32_t lota_get32(const uint8_t *p);
void lota_put32(uint8_t *p, uint32_t v);
void lota_hmac(const uint8_t key[LOTA_KEY_SIZE], const uint8_t *p, size_t n, uint8_t out[32]);
bool lota_image_header_valid(const uint8_t *p, uint32_t image_size);
void lota_receiver_init(lota_receiver_t *, uint32_t board, const uint8_t key[LOTA_KEY_SIZE],
                        lota_storage_t storage, void *context);
/* Returns response length, or zero for unauthenticated / unrecognised traffic.
 * ACKs report the next durable byte offset. Input and output may not alias.
 */
size_t lota_receive(lota_receiver_t *, const uint8_t *, size_t, uint8_t response[LOTA_FRAME_MAX]);
/* 40-byte ID-only beacon. No session key is transmitted. */
size_t lota_discovery(const uint8_t key[16], uint32_t board, uint32_t frequency,
                      bool recovery, uint8_t out[40]);
#endif
