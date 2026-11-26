~/.venvs/meshcore/bin/pio run -e Heltec_E290_companion_ble_wifi_ota
mv .pio/build/Heltec_E290_companion_ble_wifi_ota/firmware.bin ../../firmware/Heltec_E290_lora_ota_companion_v3.6.bin
~/.venvs/meshcore/bin/pio run -e Xiao_S3_WIO_repeater
mv .pio/build/Xiao_S3_WIO_repeater/firmware.bin ../../firmware/Xiao_S3_WIO_repeater_v3.6.bin
~/.venvs/meshcore/bin/pio run -e Heltec_E290_2W_companion_ble_wifi_ota
mv .pio/build/Heltec_E290_2W_companion_ble_wifi_ota/firmware.bin ../../firmware/Heltec_E290_2W_lora_ota_companion_v3.6.bin
~/.venvs/meshcore/bin/pio run -e WioTrackerL1Pro_companion_ble_ota
mv .pio/build/WioTrackerL1Pro_companion_ble_ota/firmware.zip ../../firmware/WioTrackerL1Pro_companion_ble_ota_v3.6.zip
~/.venvs/meshcore/bin/pio run -e RAK_4631_repeater
mv .pio/build/RAK_4631_repeater/firmware.zip ../../firmware/RAK_4631_repeater-v1.18.0-LoraOTA-RLY-v2.5.zip
~/.venvs/meshcore/bin/pio run -e RAK_3401_repeater
mv .pio/build/RAK_3401_repeater/firmware.zip ../../firmware/RAK_3401_repeater-v1.18.0-LoraOTA-RLY-v2.5.zip
~/.venvs/meshcore/bin/pio run -e Xiao_nrf52_repeater
mv .pio/build/Xiao_nrf52_repeater/firmware.zip ../../firmware/Xiao_nrf52_repeater-v1.18.0-LoraOTA-RLY-v2.5.zip
~/.venvs/meshcore/bin/pio run -e RAK_4631_sensor
mv .pio/build/RAK_4631_sensor/firmware.zip ../../firmware/RAK_4631_sensor-v1.18.0-LoraOTA-RLY-v2.5.zip
~/.venvs/meshcore/bin/pio run -e LilyGo_T-Echo_Card_companion_ble_ota
mv .pio/build/LilyGo_T-Echo_Card_companion_ble_ota/firmware.zip ../../firmware/LilyGo_T-Echo_Card_companion_ble_ota_v3.6.zip
~/.venvs/meshcore/bin/pio run -e ThinkNode_M1_companion_ble_ota
mv .pio/build/ThinkNode_M1_companion_ble_ota/firmware.zip ../../firmware/ThinkNode_M1_companion_ble_ota_v3.6.zip
~/.venvs/meshcore/bin/pio run -e SenseCap_Solar_repeater_loraota
mv .pio/build/SenseCap_Solar_repeater_loraota/firmware.zip ../../firmware/SenseCap_Solar_repeater_loraota_v3.6.zip

cd /local/systems/meshcore/firmware
unzip RAK_3401_repeater-v1.18.0-LoraOTA-RLY-v2.5.zip firmware.bin ; mv firmware.bin RAK_3401_repeater-v1.18.0-LoraOTA-RLY-v2.5.bin
unzip RAK_4631_repeater-v1.18.0-LoraOTA-RLY-v2.5.zip firmware.bin ; mv firmware.bin RAK_4631_repeater-v1.18.0-LoraOTA-RLY-v2.5.bin
unzip Xiao_nrf52_repeater-v1.18.0-LoraOTA-RLY-v2.5.zip firmware.bin; mv firmware.bin Xiao_nrf52_repeater-v1.18.0-LoraOTA-RLY-v2.5.bin
unzip RAK_4631_sensor-v1.18.0-LoraOTA-RLY-v2.5.zip firmware.bin ; mv firmware.bin RAK_4631_sensor-v1.18.0-LoraOTA-RLY-v2.5.bin
