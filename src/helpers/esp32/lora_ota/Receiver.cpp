#if defined(MESHCORE_ESP32_LORA_OTA)
/* SPDX-License-Identifier: MIT */
#include "Receiver.h"
#include "../../../../examples/simple_sensor/lora_sender/Protocol.h"
#include <string.h>

uint32_t lota_get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
void lota_put32(uint8_t *p, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}
void lota_hmac(const uint8_t key[16], const uint8_t *p, size_t n, uint8_t out[32]) {
    lora_sender::hmac(key,p,n,out);
}
bool lota_image_header_valid(const uint8_t *p, uint32_t image_size) {
    return image_size>=LOTA_CHUNK && image_size<=lora_sender::MAX_IMAGE_SIZE &&
           lora_sender::esp32ImageHeader(p, LOTA_CHUNK);
}
void lota_receiver_init(lota_receiver_t *r, uint32_t board, const uint8_t key[LOTA_KEY_SIZE],
                        lota_storage_t storage, void *context) {
    memset(r, 0, sizeof(*r));
    r->sf=7; r->bw=5; r->cr=1;
    r->board = board; r->storage = storage; r->context = context;
    memcpy(r->key, key, LOTA_KEY_SIZE);
}
static size_t reply(lota_receiver_t *r, uint32_t transfer, uint8_t status, uint8_t *out) {
    uint8_t tag[32];
    out[0] = 'L'; out[1] = 'O'; out[2] = LOTA_ABI; out[3] = LOTA_ACK;
    lota_put32(out + 4, transfer); lota_put32(out + 8, r->next); out[12] = status;
    lota_hmac(r->key, out, 13, tag); memcpy(out + 13, tag, LOTA_TAG);
    return 13 + LOTA_TAG;
}
size_t lota_receive(lota_receiver_t *r, const uint8_t *p, size_t n, uint8_t out[LOTA_FRAME_MAX]) {
    uint8_t tag[32], different = 0;
    if (n < LOTA_HEADER + LOTA_TAG || n > LOTA_FRAME_MAX ||
        p[0] != 'L' || p[1] != 'O' || p[2] != LOTA_ABI) return 0;
    lota_hmac(r->key, p, n - LOTA_TAG, tag);
    for (unsigned i = 0; i < LOTA_TAG; ++i) different |= tag[i] ^ p[n - LOTA_TAG + i];
    if (different) return 0;
    uint32_t transfer = lota_get32(p + 4), offset = lota_get32(p + 8);
    size_t length = n - LOTA_HEADER - LOTA_TAG;
    const uint8_t *data = p + LOTA_HEADER;
    uint8_t status = LOTA_BAD_STATE;
    if (p[3] == LOTA_CONFIG || p[3] == LOTA_CONFIG_FSK) {
        if (!r->have_manifest || transfer!=r->transfer || r->done || r->failed ||
            !offset || offset<r->config_id) return 0;
        bool fsk=p[3]==LOTA_CONFIG_FSK;
        if(fsk) {
            if(length!=10||!lota_fsk_valid(lota_get32(data),lota_get32(data+4),data[8],data[9]))return 0;
            if(offset==r->config_id&&(!r->fsk||r->fsk_br!=lota_get32(data)||
               r->fsk_dev!=lota_get32(data+4)||r->fsk_bw!=data[8]||r->fsk_shape!=data[9]))return 0;
            r->fsk_br=lota_get32(data);r->fsk_dev=lota_get32(data+4);r->fsk_bw=data[8];r->fsk_shape=data[9];
        } else {
            if(length!=3||!lota_link_valid(data[0],data[1],data[2]))return 0;
            if(offset==r->config_id&&(r->fsk||r->sf!=data[0]||r->bw!=data[1]||r->cr!=data[2]))return 0;
            r->sf=data[0];r->bw=data[1];r->cr=data[2];
        }
        r->config_id=offset;r->fsk=fsk;
        r->config_pending=true;
        reply(r,transfer,LOTA_READY,out);
        out[3]=LOTA_CONFIG_ACK; lota_put32(out+8,offset);
        lota_hmac(r->key,out,13,tag); memcpy(out+13,tag,LOTA_TAG);
        return 29;
    }
    if (p[3] == LOTA_BEGIN) {
        if (length != 44 || offset || !transfer) return reply(r, transfer, LOTA_BAD_IMAGE, out);
        lota_manifest_t m;
        m.board = lota_get32(data); m.app_start = lota_get32(data + 4); m.size = lota_get32(data + 8);
        memcpy(m.sha256, data + 12, sizeof(m.sha256));
        if (m.board != r->board || m.app_start != lora_sender::ESP32_APP_START || m.size < LOTA_CHUNK ||
            m.size > lora_sender::MAX_IMAGE_SIZE) return reply(r, transfer, LOTA_BAD_IMAGE, out);
        if (r->have_manifest && transfer == r->transfer) {
            /* An identical retry is harmless, including after a lost ACK. A
             * transfer ID must never be reused for different image contents. */
            if (memcmp(&m, &r->manifest, sizeof(m)) || r->failed)
                return reply(r, transfer, LOTA_BAD_STATE, out);
        } else {
            if (r->done) return reply(r, transfer, LOTA_BAD_STATE, out);
            r->config_id=0; r->config_pending=false;
            r->manifest = m; r->transfer = transfer; r->next = 0;
            r->have_manifest = true; r->writing = false; r->failed = false;
        }
        status = r->done ? LOTA_DONE : (r->writing ? LOTA_WRITTEN : LOTA_READY);
    } else if (!r->have_manifest || transfer != r->transfer || r->failed) {
        status = LOTA_BAD_STATE;
    } else if (p[3] == LOTA_DATA && !r->done) {
        if (offset > r->manifest.size || length !=
            ((r->manifest.size - offset < LOTA_CHUNK) ? r->manifest.size - offset : LOTA_CHUNK) ||
            !length || offset % LOTA_CHUNK) return reply(r, transfer, LOTA_BAD_STATE, out);
        if (offset < r->next && offset + length <= r->next) {
            status = r->storage.matches(r->context, offset, data, length) ? LOTA_WRITTEN : LOTA_BAD_IMAGE;
        } else if (offset == r->next) {
            if (!r->writing) {
                if (offset || !lota_image_header_valid(data, r->manifest.size))
                    return reply(r, transfer, LOTA_BAD_IMAGE, out);
                /* Persist the recovery latch before touching the inactive slot.
                 * The running ESP32 app is never overwritten. */
                r->started = true;
                if (!r->storage.begin(r->context, &r->manifest)) {
                    r->failed = true; return reply(r, transfer, LOTA_IO_ERROR, out);
                }
                r->writing = true;
            }
            if (r->storage.write(r->context, offset, data, length)) {
                r->next += (uint32_t)length; status = LOTA_WRITTEN;
            } else { r->failed = true; status = LOTA_IO_ERROR; }
        }
    } else if (p[3] == LOTA_END && !length && offset == r->manifest.size && r->next == offset) {
        if (r->done || r->storage.finish(r->context, &r->manifest)) { r->done = true; status = LOTA_DONE; }
        else { r->failed = true; status = LOTA_BAD_IMAGE; }
    } else if (p[3] == LOTA_STATUS && !length) {
        status = r->done ? LOTA_DONE : (r->writing ? LOTA_WRITTEN : LOTA_READY);
    }
    return reply(r, transfer, status, out);
}

size_t lota_discovery(const uint8_t key[16], uint32_t board, uint32_t frequency,
                      bool recovery, uint8_t out[40]) {
    static const uint8_t label[] = "MeshCoreLoRaOTA.discovery";
    uint8_t mac[32];
    memset(out, 0, 40);
    out[0]='L'; out[1]='O'; out[2]=LOTA_ABI; out[3]=0x81;
    lota_put32(out+4,board); lota_put32(out+8,frequency);
    lota_hmac(key,label,sizeof(label)-1,mac); memcpy(out+12,mac,8);
    out[20]=recovery ? 1 : 0;
    lota_hmac(key,out,24,mac); memcpy(out+24,mac,16);
    return 40;
}

#endif
