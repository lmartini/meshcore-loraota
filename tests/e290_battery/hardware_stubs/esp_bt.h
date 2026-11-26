#pragma once
#define ESP_BT_CONTROLLER_STATUS_ENABLED 1
inline int esp_bt_controller_get_status(){return 1;}
inline void esp_bt_controller_disable(){events.push_back("bt_controller");}
