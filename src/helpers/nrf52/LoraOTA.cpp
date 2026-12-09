/* SPDX-License-Identifier: MIT */
#if defined(NRF52_PLATFORM) && defined(MESHCORE_LORA_OTA)
#include "LoraOTA.h"
#include "LoraOTAParser.h"
#include <Packet.h>
#include <Arduino.h>
#include <nrf_soc.h>
#include <nrf_sdm.h>
#include <Adafruit_nRFCrypto.h>

#ifndef USE_CC310_HW_CRYPTO
#error LoRa OTA requires USE_CC310_HW_CRYPTO for its session-key generator
#endif

/* RAK3401's variant also defines the legacy RAK_4631 compatibility macro. */
#if defined(PROMICRO) && defined(EBYTE_E22_900M33S)
#define LOTA_BOARD_ID 9033u
#elif defined(RAK_3401)
#define LOTA_BOARD_ID 3401u
#elif defined(RAK_4631)
#define LOTA_BOARD_ID 4631u
#elif defined(XIAO_NRF52) || defined(SENSECAP_SOLAR)
#define LOTA_BOARD_ID 52840u
#else
#error MESHCORE_LORA_OTA supports only RAK4631, RAK3401, XIAO nRF52840 SenseCAP Solar and ProMicro E22-900M33S
#endif

/* KEEP in the dedicated linker script. Checked by the sender and receiver. */
__attribute__((section(".lora_app_marker"), used, aligned(4)))
const lota_app_marker_t lora_ota_app_marker = {LOTA_APP_MARKER, LOTA_ABI, LOTA_BOARD_ID, LOTA_APP_START, 0};

namespace nrf52_lora_ota {
static lota_request_t request;
static bool pending = false, tx_active = false, ready = false, confirmed = false;
static uint32_t requested_at, ready_at, flash_attempt_at;
static bool flash_submitted = false;
static bool waiting_for_reply = false;
static const mesh::Packet* reply_packet = nullptr;
static uint8_t reply_hash[MAX_HASH_SIZE];
static constexpr uint32_t REPLY_WAIT_MS = 120000;

bool isPending() { return pending; }

static void cancelPending() {
    pending = false;
    waiting_for_reply = false;
    reply_packet = nullptr;
    memset(&request, 0, sizeof(request));
}

void waitForReply(const mesh::Packet* packet) {
    if (!pending) return;
    if (!packet) { cancelPending(); return; }
    reply_packet = packet;
    packet->calculatePacketHash(reply_hash);
    waiting_for_reply = true;
    requested_at = millis();
}

void replyTxComplete(const mesh::Packet* packet, bool success) {
    if (!pending || !waiting_for_reply || packet != reply_packet) return;
    // Packet pool addresses are reused: also check the payload identity.
    uint8_t hash[MAX_HASH_SIZE];
    packet->calculatePacketHash(hash);
    if (memcmp(hash, reply_hash, sizeof(hash))) return;
    if (!success || (uint32_t)(millis() - requested_at) >= REPLY_WAIT_MS) {
        cancelPending();
        return;
    }
    waiting_for_reply = false;
    reply_packet = nullptr;
    requested_at = millis();  // ten-second grace starts at successful TX completion
}
static const lota_metadata_t *const metadata = (const lota_metadata_t *)LOTA_METADATA_ADDRESS;

bool installed() {
    const lota_caps_t *c = (const lota_caps_t *)LOTA_CAPS_ADDRESS;
    return c->magic == LOTA_CAPS_MAGIC && c->abi == LOTA_ABI && c->board == LOTA_BOARD_ID &&
           c->app_start == LOTA_APP_START && c->app_end == LOTA_APP_END &&
           c->mailbox == LOTA_MAILBOX_ADDRESS && c->metadata == LOTA_METADATA_ADDRESS;
}
bool bleDfuAvailable() {
    const lota_caps_t *c = (const lota_caps_t *)LOTA_CAPS_ADDRESS;
    return installed() && (c->reserved & 1u) != 0;
}
bool handleCommand(const char *command, char *reply) {
    if (strncmp(command, "start loraota", 13)) return false;
    uint32_t frequency, timeout;
    if (!lota_parse_command(command, &frequency, &timeout)) {
        strcpy(reply, "Error: start loraota <863..928 MHz> <10..3600 seconds>"); return true;
    }
    if (!installed()) { strcpy(reply, "Error: matching LoRa OTA bootloader required"); return true; }
    if (pending) { strcpy(reply, "Error: LoRa OTA already scheduled"); return true; }
    memset(&request, 0, sizeof(request));
    request.magic = LOTA_MAGIC; request.abi = LOTA_ABI; request.board = LOTA_BOARD_ID;
    request.frequency_hz = frequency; request.idle_seconds = timeout;
    /* Hardware TRNG, already initialised by NRF52Board::begin(). Never use
     * Arduino random() or radio RSSI as an update authentication key. */
    if (!nRFCrypto.Random.generate(request.key, sizeof(request.key))) {
        strcpy(reply, "Error: hardware random generator failed"); return true;
    }
    request.crc = lota_crc32(&request, offsetof(lota_request_t, crc));
    if (!lota_request_valid(&request, LOTA_BOARD_ID)) {
        strcpy(reply, "Error: invalid LoRa OTA request"); return true;
    }
    char key_hex[33];
    const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < sizeof(request.key); ++i) {
        key_hex[2*i] = hex[request.key[i] >> 4]; key_hex[2*i+1] = hex[request.key[i] & 15];
    }
    key_hex[32] = 0;
    /* Stay within the smallest CLI reply buffer in the supported roles. */
    snprintf(reply, 128, "OK loraota %lu.%06lu %lus; starts in 10s; key=%s",
             (unsigned long)(frequency / 1000000), (unsigned long)(frequency % 1000000),
             (unsigned long)timeout, key_hex);
    requested_at = millis(); pending = true;
    return true;
}
void bootComplete() {
    ready = true; ready_at = millis();
    confirmed = !installed() || !lota_metadata_valid(metadata, LOTA_BOARD_ID) || metadata->confirmed == 0;
}
void transmitting(bool active) { tx_active = active; }

static void confirm() {
    if (confirmed || !ready || (uint32_t)(millis() - ready_at) < 10000) return;
    if (!lota_metadata_valid(metadata, LOTA_BOARD_ID) || metadata->complete != 0 || metadata->trial_started != 0) return;
    if (*(const volatile uint32_t *)(LOTA_METADATA_ADDRESS + offsetof(lota_metadata_t, confirmed)) == 0) {
        confirmed = true; return;
    }
    uint32_t now = millis();
    if (flash_submitted && (uint32_t)(now - flash_attempt_at) < 1000) return;
    flash_attempt_at = now; flash_submitted = true;
    static uint32_t zero = 0; // SoftDevice requires the source buffer in RAM
    uint32_t *word = (uint32_t *)(LOTA_METADATA_ADDRESS + offsetof(lota_metadata_t, confirmed));
    uint8_t sd_enabled = 0;
    sd_softdevice_is_enabled(&sd_enabled);
    if (sd_enabled) {
        // Async; the source word must outlive the SoftDevice operation. Read
        // back on the next loop and retry if flash was busy / the operation failed.
        (void)sd_flash_write(word, &zero, 1);
    } else {
        uint32_t interrupt_mask = __get_PRIMASK();
        __disable_irq();
        NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
        while (!NRF_NVMC->READY) {}
        *(volatile uint32_t *)word = 0;
        while (!NRF_NVMC->READY) {}
        NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
        while (!NRF_NVMC->READY) {}
        __DSB(); __ISB();
        __set_PRIMASK(interrupt_mask);
    }
}
void loop() {
    confirm();
    /* Feed only after setup completed. Feeding in an ISR would conceal a hung
     * setup or main loop. Continue feeding after confirmation: WDT cannot stop. */
    if (ready && (confirmed || (uint32_t)(millis() - ready_at) < 30000) && NRF_WDT->RUNSTATUS) {
        for (unsigned i = 0; i < 8; ++i)
            if (NRF_WDT->RREN & (1u << i)) NRF_WDT->RR[i] = WDT_RR_RR_Reload;
    }
    // Do not abandon an outstanding first-boot confirmation. If its flash write
    // keeps failing, stop feeding after the grace period and recover by watchdog.
    if (pending && waiting_for_reply) {
        if ((uint32_t)(millis() - requested_at) >= REPLY_WAIT_MS) cancelPending();
        return;  // never reboot while the key-bearing reply is queued
    }
    if (!pending || !confirmed || tx_active || (uint32_t)(millis() - requested_at) < 10000) return;
    // Both linker scripts reserve this mailbox; it cannot overlap a task stack.
    uint8_t sd_enabled = 0;
    sd_softdevice_is_enabled(&sd_enabled);
    if (sd_enabled) {
        if (sd_power_gpregret_clr(0, 0xff) != NRF_SUCCESS ||
            sd_power_gpregret_set(0, LOTA_REQUEST_MAGIC) != NRF_SUCCESS) return;
    } else NRF_POWER->GPREGRET = LOTA_REQUEST_MAGIC;
    __disable_irq();
    memcpy((void *)LOTA_MAILBOX_ADDRESS, &request, sizeof(request));
    __DSB(); NVIC_SystemReset();
}
}
#endif
