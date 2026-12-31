// SPDX-License-Identifier: MIT
#ifdef MESHCORE_WIO_L1_OTA
#include "Port.h"
#include <Arduino.h>
#include <Mesh.h>
#include "../MyMesh.h"
#include "../lora_ota/App.h"
#include "Storage.h"
#include <helpers/MultiSerialInterface.h>
#include <helpers/nrf52/SerialBLEInterface.h>
#include <InternalFileSystem.h>
#include <CustomLFS.h>
#include "UITask.h"
MultiSerialInterface interface_manager;
SerialBLEInterface bluetooth_interface;
CustomLFS ExtraFS(0xD4000,0x19000,128);
DataStore store(InternalFS,ExtraFS,rtc_clock);
StdRNG fast_rng;
SimpleMeshTables tables;
MyMesh the_mesh(radio_driver,fast_rng,rtc_clock,tables,store);
static void updateCompanionInterface(){
  static bool suspended=false,registered=false,was_enabled=false;
  bool active=companion_ota::active();if(active==suspended)return;suspended=active;
  if(active){
    was_enabled=bluetooth_interface.isEnabled();
    registered=interface_manager.removeInterface(&bluetooth_interface);
    if(registered)bluetooth_interface.disable();
  }else if(registered){
    interface_manager.addInterface(InterfaceType::Bluetooth,&bluetooth_interface);
    if(was_enabled)bluetooth_interface.enable();
  }
}
void setup(){
  lora_sender::storage.beginUSB();
  TinyUSBDevice.detach();delay(10);TinyUSBDevice.attach();
  Serial.begin(115200);board.begin();
  DisplayDriver* disp=display.begin()?&display:nullptr;
  if(!radio_init()){Serial.println("Radio init failed");while(true)delay(1000);}
  fast_rng.begin(radio_driver.getRngSeed());
  InternalFS.begin();ExtraFS.begin();store.begin();the_mesh.begin();
  uint32_t pin=the_mesh.getNodePrefs()->ble_pin;
  if(!pin){if(disp){StdRNG rng;pin=rng.nextInt(100000,999999);}else pin=BLE_PIN_CODE;}
  the_mesh.setBLEPin(pin);
  bluetooth_interface.begin("",the_mesh.getNodePrefs()->node_name,the_mesh.getBLEPin());
  interface_manager.addInterface(InterfaceType::Bluetooth,&bluetooth_interface);
  the_mesh.startInterface(interface_manager);sensors.begin();
#if ENV_INCLUDE_GPS == 1
  the_mesh.applyGpsPrefs();
#endif
  ui_task.begin(disp,&sensors,the_mesh.getNodePrefs(),&interface_manager,&the_mesh,the_mesh.getBLEPin(),FIRMWARE_VERSION,FIRMWARE_BUILD_DATE);the_mesh.setListener(&ui_task);
  companion_ota::begin(the_mesh.getNodePrefs(),[](){ui_task.gotoHomeScreen();});
  board.onBootComplete();
}
void loop(){
  the_mesh.loop();
#ifdef HSM_COMPANION
  if(the_mesh.hsmBusy()){interface_manager.loop();rtc_clock.tick();board.loop();return;}
#endif
  interface_manager.loop();
  companion_ota::loop(the_mesh.radioQuiescent());updateCompanionInterface();
  if(!companion_ota::active()){sensors.loop();ui_task.loop();}
  rtc_clock.tick();board.loop();
  if(!companion_ota::active()&&!companion_ota::transitioning()&&!the_mesh.hasPendingWork())board.sleep(0);
}
#endif
