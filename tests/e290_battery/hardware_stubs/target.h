#pragma once
#include <MeshCore.h>
#define P_LORA_RESET 12
#define P_LORA_NSS 8
#define PIN_VEXT_EN 18
#define PIN_VEXT_EN_ACTIVE HIGH
#define PIN_ADC_CTRL 46
#define PIN_VBAT_READ 7
#define P_LORA_TX_LED 45
#ifdef HELTEC_E290_2W
#define SX126X_RXEN 17
#endif
struct MockRadio {
 int sleep_result=0;
 void clearDio1Action(){events.push_back("irq");}
 int sleep(bool){events.push_back("radio");return sleep_result;}
};
#define RADIO_CLASS MockRadio
extern mesh::MainBoard board;
struct MockDisplay {void turnOff(){events.push_back("display");}};
extern MockDisplay display;
struct MockGPS {void stop(){events.push_back("gps");}};
struct MockSensors {MockGPS* getLocationProvider(){return nullptr;}};
extern MockSensors sensors;
#define PIN_BOARD_SDA 39
#define PIN_BOARD_SCL 38
inline void delay(unsigned ms) { fake_ms+=ms; }
struct MockWire {
 void begin(int sda,int scl){assert(sda==39 && scl==38 && levels[18]==HIGH);}
 void end(){events.push_back("wire");}};
extern MockWire Wire;
