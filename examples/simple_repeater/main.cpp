#include <Arduino.h>   // needed for PlatformIO
#include <Mesh.h>

#include "MyMesh.h"
#ifdef E290_REPEATER
#include "../companion_radio/E290BatteryProtection.h"
#endif
#include <helpers/RadioStartup.h>
#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
  #include <helpers/RuntimeBatteryGuard.h>
  RuntimeBatteryGuard battery_guard(board);
  static void prepareBatteryMonitor() {
#if defined(RAK_4631) || defined(RAK_3401)
    // INA can share the switched sensor rail. Do not release radio reset.
    digitalWrite(WB_IO2, HIGH);
    pinMode(WB_IO2, OUTPUT);
#endif
    Wire.begin();
  }
  static void qualifyExternalBattery() {
    battery_guard.beforeRadio(radio_startup::feedStartupWatchdogs);
  }
#endif

#ifdef DISPLAY_CLASS
#ifdef XIAO_S3_EXPANSION_OLED
  static bool display_ready = false;
#endif
#endif

#ifdef ETHERNET_ENABLED
  #define ETHERNET_CLI_BANNER "MeshCore Repeater CLI"
  #include <helpers/nrf52/EthernetCLI.h>
#endif

StdRNG fast_rng;
SimpleMeshTables tables;

MyMesh the_mesh(board, radio_driver, *new ArduinoMillis(), fast_rng, rtc_clock, tables);

#ifdef HSM_REPEATER
// Accept 51 full precision centers locally. Existing commands retain their limits.
static char command[600];
static bool discardLongLine=false;
#else
static char command[160];
#endif
#ifdef ETHERNET_ENABLED
static char ethernet_command[160];
#endif

// For power saving
unsigned long POWERSAVING_FIRSTSLEEP_SECS = 120; // The first sleep (if enabled) from boot

#if defined(PIN_USER_BTN) && defined(_SEEED_SENSECAP_SOLAR_H_)
static unsigned long userBtnDownAt = 0;
#define USER_BTN_HOLD_OFF_MILLIS 1500
#endif

void setup() {
  Serial.begin(115200);
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  const TickType_t usb_start = xTaskGetTickCount();
  do {
    radio_startup::debugFeedInternalWatchdog();
    delay(10);
  } while (!Serial && (TickType_t)(xTaskGetTickCount() - usb_start) < pdMS_TO_TICKS(20000));
  radio_startup::debugTrace("BOOT: setup entered");
#endif
  delay(1000);

#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: beginBoard starting");
#endif
#ifdef E290_REPEATER
  e290_battery::beforeBoardBegin();
#endif
  radio_startup::beginBoard();
#ifdef E290_REPEATER
  // Keep the I2C rail on when the e-paper driver releases its own claim.
  board.periph_power.claim();
  delay(50);
#endif
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: beginBoard complete");
#endif
#ifdef MESHCORE_ESP32_LORA_OTA
  esp32_lora_ota::bootRecovery();
#endif
#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
  // Restore battery settings before radio startup. InternalFS.begin() is
  // idempotent; the normal IdentityStore setup below remains unchanged.
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: battery settings filesystem starting");
#endif
  if (InternalFS.begin()) {
    battery_guard.begin(&InternalFS);
  } else {
    Serial.println("Battery: unable to mount settings, using compiled defaults");
  }
  battery_guard.setMonitorPower(prepareBatteryMonitor);
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: battery recovery gate starting");
#endif
  if (!battery_guard.externalSource()) battery_guard.waitForRecovery(radio_startup::feedStartupWatchdogs);
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: battery recovery gate returned");
#endif
#endif

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.begin();
#endif


#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: beginRadio starting");
#endif
#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
#if defined(EBYTE_E22_900M33S)
  // The boosted supply/CPU ADC cannot qualify this target's cell voltage.
  // The INA guard alone controls protection; missing INA is warning-only.
  if (!battery_guard.settings().enabled) Serial.println("Battery: protection disabled; enable with battery.protect on");
  radio_startup::beginRadio(qualifyExternalBattery, true);
#else
  radio_startup::beginRadio(qualifyExternalBattery, battery_guard.externalSource());
#endif
#elif defined(E290_REPEATER)
  // beforeBoardBegin already qualified the selected source, including LTO.
  if (!radio_init()) e290_battery::radioFailed();
#else
  radio_startup::beginRadio();
#endif
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: beginRadio complete");
#endif

#ifdef DISPLAY_CLASS
  if (display.begin()) {
#ifdef XIAO_S3_EXPANSION_OLED
    display_ready = true;
#endif
    display.startFrame();
    display.setCursor(0, 0);
    display.print("Please wait...");
    display.endFrame();
  }
#endif


#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: RNG starting");
#endif
  fast_rng.begin(radio_driver.getRngSeed());
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: RNG complete");
#endif

  FILESYSTEM* fs;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: identity filesystem starting");
#endif
  InternalFS.begin();
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: identity filesystem returned");
#endif
  fs = &InternalFS;
  IdentityStore store(InternalFS, "");
#elif defined(ESP32)
  SPIFFS.begin(true);
  fs = &SPIFFS;
  IdentityStore store(SPIFFS, "/identity");
#elif defined(RP2040_PLATFORM)
  LittleFS.begin();
  fs = &LittleFS;
  IdentityStore store(LittleFS, "/identity");
  store.begin();
#else
  #error "need to define filesystem"
#endif
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: identity load starting");
#endif
  if (!store.load("_main", the_mesh.self_id)) {
    MESH_DEBUG_PRINTLN("Generating new keypair");
    the_mesh.self_id = radio_new_identity();   // create new random identity
    int count = 0;
    while (count < 10 && (the_mesh.self_id.pub_key[0] == 0x00 || the_mesh.self_id.pub_key[0] == 0xFF)) {  // reserved id hashes
      the_mesh.self_id = radio_new_identity(); count++;
    }
    store.save("_main", the_mesh.self_id);
  }

  Serial.print("Repeater ID: ");
  mesh::Utils::printHex(Serial, the_mesh.self_id.pub_key, PUB_KEY_SIZE); Serial.println();

  command[0] = 0;
#ifdef ETHERNET_ENABLED
  ethernet_command[0] = 0;
#endif

#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: sensors.begin starting");
#endif
  sensors.begin();
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: sensors.begin complete");
#endif

#if defined(RAK_4631) && !defined(RAK_3401)
// Enable WisBlock switched 3.3V supply
  pinMode(WB_IO2, OUTPUT);
  digitalWrite(WB_IO2, HIGH);

// Initialize RAK13001 relay to LOW
  digitalWrite(WB_IO4, LOW);
  pinMode(WB_IO4, OUTPUT);
// Optocoupler input
  pinMode(WB_SW1, INPUT_PULLUP);
#endif
  
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: mesh.begin starting");
#endif
  the_mesh.begin(fs);
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: mesh.begin complete");
#endif

#ifdef DISPLAY_CLASS
#ifdef XIAO_S3_EXPANSION_OLED
  if (display_ready)
#endif
  ui_task.begin(the_mesh.getNodePrefs(), FIRMWARE_BUILD_DATE, FIRMWARE_VERSION, "< Repeater >");
#endif

#ifdef ETHERNET_ENABLED
  ethernet_start_task();
#endif

  // send out initial zero hop Advertisement to the mesh
#if ENABLE_ADVERT_ON_BOOT == 1
  the_mesh.sendSelfAdvertisement(16000, false);
#endif

#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: onBootComplete starting");
#endif
  board.onBootComplete();
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  radio_startup::debugTrace("BOOT: setup complete");
#endif
}

void loop() {
#if defined(MESH_DEBUG) && defined(NRF52_PLATFORM)
  static bool cli_reported = false;
  if (!cli_reported && Serial) {
    cli_reported = true;
    radio_startup::debugTrace("BOOT: CLI loop entered");
  }
#endif
  // Handle Serial CLI
  int len = strlen(command);
  // `command` must stay NUL-terminated within its bounds. If it ever isn't,
  // strlen() above can return >= sizeof(command) and the loop below would then
  // index past the buffer, so clamp defensively.
  if (len >= (int)sizeof(command)) {
    command[0] = 0;
    len = 0;
  }
  while (Serial.available() && len < sizeof(command)-1) {
    char c = Serial.read();
    if (c != '\n') {
      command[len++] = c;
      command[len] = 0;
#ifdef HSM_REPEATER
      // Do not echo credentials. Accept the optional CLI prefix and indentation.
      const char* visible=command;
      while (*visible==' ') ++visible;
      if (strlen(visible)>=3 && visible[2]=='|') visible+=3;
      if (!strncmp(visible,"set ",4)) {
        visible+=4;
        while (*visible==' ') ++visible;
      }
      if (!discardLongLine && strncmp(visible,"hsm.password",12) && strncmp(visible,"hsm ",4)) Serial.print(c);
#else
      Serial.print(c);
#endif
    }
    if (c == '\r') break;
  }
#ifdef HSM_REPEATER
  if (len==sizeof(command)-1 && command[len-1]!='\r') discardLongLine=true;
  if (discardLongLine) {
    if (len && command[len-1]=='\r') {
      discardLongLine=false;
      Serial.println("ERR line too long");
#if defined(Vision_Master_E290) && defined(DISPLAY_CLASS)
      ui_task.console.append("ERR line too long");
#endif
    }
    command[0]=0;
    len=0;
  }
#else
  if (len == sizeof(command)-1) {  // buffer full: treat as a completed line
    command[sizeof(command)-2] = '\r';  // place end-of-line marker inside the buffer
    command[sizeof(command)-1] = 0;     // keep the buffer NUL-terminated
  }
#endif
  if (len > 0 && command[len - 1] == '\r') {  // received complete line
    Serial.print('\n');
    command[len - 1] = 0;  // replace newline with C string null terminator
    char reply[160];
    reply[0] = 0;
#ifdef ETHERNET_ENABLED
    if (!ethernet_handle_command(command, reply)) {
      the_mesh.handleCommand(0, command, reply);
    }
#else
#ifdef HSM_REPEATER
    if (len>=160 && strncmp(command,"set hsm.freq ",13)) {
      strcpy(reply,"ERR line too long");
#if defined(Vision_Master_E290) && defined(DISPLAY_CLASS)
      ui_task.console.append(reply);
#endif
    }
    else
#endif
    the_mesh.handleCommand(0, command, reply);  // NOTE: there is no sender_timestamp via serial!
#endif
    if (reply[0]) {
      Serial.print("  -> "); Serial.println(reply);
    }

#ifdef HSM_REPEATER
    memset(command,0,sizeof(command));
#else
    command[0] = 0;  // reset command buffer
#endif
  }

#ifdef E290_REPEATER
  e290_battery::poll();
#endif
  board.loop();   // let the board feed its watchdog, run periodic housekeeping
#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
  battery_guard.poll();  // performs a low-voltage SYSTEMOFF only after 3 confirmed ADC reads
#endif

#ifdef ETHERNET_ENABLED
  ethernet_loop_maintain();
  if (ethernet_read_line(ethernet_command, sizeof(ethernet_command))) {
    char reply[160];
    reply[0] = 0;
    if (!ethernet_handle_command(ethernet_command, reply)) {
      the_mesh.handleCommand(0, ethernet_command, reply);
    }
    ethernet_send_reply(reply);
    ethernet_command[0] = 0;
  }
#endif

#if defined(PIN_USER_BTN) && defined(_SEEED_SENSECAP_SOLAR_H_) && !defined(DISPLAY_CLASS)
  // Hold the user button to power off the SenseCAP Solar repeater.
  int btnState = digitalRead(PIN_USER_BTN);
  if (btnState == LOW) {
    if (userBtnDownAt == 0) {
      userBtnDownAt = millis();
    } else if ((unsigned long)(millis() - userBtnDownAt) >= USER_BTN_HOLD_OFF_MILLIS) {
      Serial.println("Powering off...");
      board.powerOff();  // does not return
    }
  } else {
    userBtnDownAt = 0;
  }
#endif

  the_mesh.loop();
#ifdef HSM_REPEATER
  if (the_mesh.hsmOwnsRadio()) {
    rtc_clock.tick();
#ifdef HAS_EXTERNAL_WATCHDOG
    external_watchdog.loop();
#endif
    return;
  }
#endif
  sensors.loop();
#ifdef DISPLAY_CLASS
#ifdef XIAO_S3_EXPANSION_OLED
  if (display_ready)
#endif
#if defined(Vision_Master_E290)
  ui_task.loop(!ui_task.console.pending() || the_mesh.canRefreshConsole());
#else
  ui_task.loop();
#endif
#endif
  rtc_clock.tick();

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif
#ifdef E290_REPEATER
  // Do not turn the two 250 ms confirmation intervals into 30 s sleeps.
  if (e290_battery::confirming()) return;
#endif
#if defined(Vision_Master_E290) && defined(DISPLAY_CLASS)
  if (ui_task.console.pending() && the_mesh.radioQuiescent()) return;
#endif
  if (the_mesh.getNodePrefs()->powersaving_enabled && !the_mesh.hasPendingWork()) {
#if defined(NRF52_PLATFORM)
    board.sleep(0); // nrf ignores seconds param, sleeps whenever possible
#else
    if (the_mesh.millisHasNowPassed(POWERSAVING_FIRSTSLEEP_SECS * 1000)) { // To check if it is time to sleep
      board.sleep(30); // Sleep. Wake up after a while or when receiving a LoRa packet
    }
#endif
  }
}
