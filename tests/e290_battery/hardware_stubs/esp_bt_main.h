#pragma once
#define ESP_BLUEDROID_STATUS_ENABLED 1
inline int esp_bluedroid_get_status(){return 1;}
inline void esp_bluedroid_disable(){events.push_back("ble");}
