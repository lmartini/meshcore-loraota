/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
/* Wire values are Semtech BW enums; these are hardware limits, not profiles. */
static inline uint32_t lota_bw(uint8_t bw) {
    static const uint32_t hz[11]={7812,15625,31250,62500,125000,250000,500000,0,10417,20833,41667};
    return bw<11?hz[bw]:0;
}
static inline bool lota_link_valid(uint8_t sf,uint8_t bw,uint8_t cr) {
    return sf>=5&&sf<=12&&lota_bw(bw)&&cr>=1&&cr<=4;
}
static inline uint32_t lota_symbol_us(uint8_t sf,uint8_t bw) {
    return ((1u<<sf)*1000000ull+lota_bw(bw)-1)/lota_bw(bw);
}
/* Conservative upper bound for a maximum frame, including CRC/header/preamble. */
static inline uint32_t lota_packet_ms(uint8_t sf,uint8_t bw,uint8_t cr) {
    uint32_t us=lota_symbol_us(sf,bw),den=4*(sf-(us>=16000?2:0));
    return ((uint64_t)(32+((8*252+44+den-1)/den)*(cr+4))*us+999)/1000;
}

/* FSK bandwidths in SX126x command encoding, not speed profiles. */
static inline uint32_t lota_fsk_bw(uint8_t code) {
    static const uint32_t hz[21]={4800,5800,7300,9700,11700,14600,19500,23400,29300,39000,46900,58600,78200,93800,117300,156200,187200,234300,312000,373600,467000};
    for(unsigned i=0;i<21;++i)if(code==(uint8_t)(31-i/3-(i%3)*8))return hz[i];
    return 0;
}
static inline bool lota_fsk_valid(uint32_t br,uint32_t dev,uint8_t bw,uint8_t shape) {
    return br>=600&&br<=300000&&dev>=600&&dev<=200000&&
           (shape==0||(shape>=8&&shape<=11))&&br+2*dev<=lota_fsk_bw(bw);
}

/* Inactivity fallback is independent of final-ACK availability. Current sender
 * profiles use 10 seconds; arbitrary slow profiles retain an airtime margin.
 * 300 bytes conservatively covers the maximum GFSK frame plus radio overhead. */
static inline uint32_t lota_link_idle_ms(uint8_t sf,uint8_t bw,uint8_t cr,
                                         bool fsk,uint32_t bitrate) {
    if(fsk && !bitrate)return 30000u;
    uint32_t packet_ms=fsk?(2400000u+bitrate-1u)/bitrate:lota_packet_ms(sf,bw,cr);
    uint32_t timeout=3u*packet_ms+5000u;
    return timeout<10000u?10000u:timeout;
}
static inline uint32_t lota_completion_wait_ms(uint32_t link_timeout) {
    return link_timeout<30000u?30000u:link_timeout;
}
