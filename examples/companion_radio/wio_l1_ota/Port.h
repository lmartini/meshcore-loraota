// SPDX-License-Identifier: MIT
#pragma once
#ifdef MESHCORE_WIO_L1_OTA
#if !defined(WIO_TRACKER_L1) || !defined(NRF52_PLATFORM) || !defined(MESHCORE_LORA_OTA_COMPANION)
#error "Use the WioTrackerL1Pro_companion_ble_ota environment"
#endif
#if defined(QSPIFLASH) || defined(ENABLE_USB_INTERFACE) || defined(ENABLE_WIFI_INTERFACE)
#error "Wio OTA owns QSPI and uses USB CDC as a text CLI, not framed companion traffic"
#endif
#endif
