#ifdef MESHCORE_LORA_OTA_SENDER
#include "lora_sender/App.h"
void setup() { lora_sender::setup(); }
void loop() { lora_sender::loop(); }
#else
#include "SensorMesh.h"
#include <helpers/RadioStartup.h>
#ifdef MESHCORE_ESP32_LORA_OTA
#include <helpers/LoRaOTA.h>
#endif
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
#include "ThresholdStore.h"
#include "SensorIntervalStore.h"
#include "SensorIOCommands.h"
#include <Wire.h>

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef DISPLAY_CLASS
#ifdef XIAO_S3_EXPANSION_OLED
  static bool display_ready = false;
#endif
#endif

// Return 0xFF if the device does not answer the Bosch chip-ID register.
// On RAK4631 sensor modules the external I2C bus is Wire (pins 13/14).
static uint8_t readBoschChipId(uint8_t address) {
  Wire.beginTransmission(address);
  Wire.write((uint8_t)0xD0);
  if (Wire.endTransmission(false) != 0) return 0xFF;
  if (Wire.requestFrom(address, (uint8_t)1) != 1) return 0xFF;
  return Wire.read();
}

class MyMesh : public SensorMesh {
public:
  MyMesh(mesh::MainBoard& board, mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng, mesh::RTCClock& rtc, mesh::MeshTables& tables)
     : SensorMesh(board, radio, ms, rng, rtc, tables), 
       battery_data(12*24, 5*60)    // 24 hours worth of battery data, every 5 minutes
  {
  }

  void beginThresholds(FILESYSTEM* fs) {
    bool restored = thresholds.begin(fs);

    // Restore saved relay configuration after sensor/GPS initialization
    sensorIOApply(thresholds);

    Serial.printf(
        "Thresholds: %s, relay enabled=%d stored=%d\n",
        restored ? "restored" : "defaults",
        (int)thresholds.relayEnabled(),
        (int)thresholds.relayOn()
    );
  }
  void beginInterval(FILESYSTEM* fs) {
          bool restored = interval_store.begin(fs, getSensorReadIntervalSecs());
          setSensorReadIntervalSecs(interval_store.seconds());
          Serial.printf("Sensor interval: %lu seconds (%s)\n",
                        (unsigned long)getSensorReadIntervalSecs(),
                        restored ? "restored" : "compiled default");
  }

protected:
  /* ========================== custom logic here ========================== */

TimeSeriesData battery_data;

// Battery alarm with hysteresis
  Trigger battery_alert;
  bool battery_alarm_active = false;
// Saved configuration for the 3 INA3221 inputs
  ThresholdStore thresholds;
// save polling interval
  SensorIntervalStore interval_store;
// INA3221 channels are configured by persistent ThresholdStore settings.
// Each input maintains independent alarm state
  Trigger ina_alert[3];
  bool ina_alarm_active[3] = {false, false, false};
// high alerts
  Trigger ina_high_alert[3];
  bool ina_high_active[3] = {false, false, false};
// RAK13001 optocoupler alarm
  Trigger opto_alert;

  void appendCustomTelemetry(uint8_t permissions, CayenneLPP& data) override {
#if defined(MESHCORE_SENSOR_RAK13001)
    if (!(permissions & TELEM_PERM_ENVIRONMENT) || !thresholds.relayEnabled()) return;

    // One board, two types. Keep this outside the auto-assigned I2C range (2–17).
    constexpr uint8_t RAK13001_CHANNEL = 18;
    data.addDigitalInput(RAK13001_CHANNEL, sensorIOInputActive());
    data.addDigitalOutput(RAK13001_CHANNEL, sensorIORelayEnergized());
#endif
  }

 
void onSensorDataRead() override {

    // ---- RAK4631 battery voltage ----
    float batt = getVoltage(TELEM_CHANNEL_SELF);

    battery_data.recordData(getRTCClock(), batt);

    // Alarm below 3.4V, clear above 3.6V
    if (!battery_alarm_active && batt < 3.4f)
        battery_alarm_active = true;

    if (battery_alarm_active && batt >= 3.6f)
        battery_alarm_active = false;

    alertIf(battery_alarm_active, battery_alert,
            HIGH_PRI_ALERT,
            "RAK4631 battery voltage LOW");

  
// Monitor INA3221 inputs 1, 2, 3.
// Physical input 1 maps to MeshCore CH2.
    for (int i = 0; i < 3; ++i) {
#if defined(RAK_SENSOR_IO_AUTO_INA)
     // A disconnected INA3221 or a substituted single-channel INA219 must
     // never trigger configured CH3/CH4 voltage alarms from missing data.
     if (!sensors.powerMonitorChannelAvailable((uint8_t)(i + 2))) {
       ina_alarm_active[i] = false;
       ina_high_active[i] = false;
       alertIf(false, ina_alert[i], HIGH_PRI_ALERT, "");
       alertIf(false, ina_high_alert[i], HIGH_PRI_ALERT, "");
       continue;
     }
#endif
     const float voltage = getVoltage(i + 2); // CH2 / CH3 / CH4

     // Low voltage alarm: trip below low limit; clear above recovery.
     const bool low_enabled = thresholds.enabled(i, ThresholdStore::ALARM_LOW);
     if (!low_enabled) {
       ina_alarm_active[i] = false;
     } else {
       if (!ina_alarm_active[i] &&
           voltage < thresholds.tripVolts(i, ThresholdStore::ALARM_LOW))
         ina_alarm_active[i] = true;
       if (ina_alarm_active[i] &&
           voltage >= thresholds.clearVolts(i, ThresholdStore::ALARM_LOW))
         ina_alarm_active[i] = false;
     }

     char msg_low[80];
     snprintf(msg_low, sizeof(msg_low), "INA3221 CH%d LOW: %.2fV",
              i + 2, (double)voltage);
     alertIf(low_enabled && ina_alarm_active[i], ina_alert[i],
             HIGH_PRI_ALERT, msg_low);

     // High voltage alarm: trip above high limit; clear below recovery.
     const bool high_enabled = thresholds.enabled(i, ThresholdStore::ALARM_HIGH);
     if (!high_enabled) {
       ina_high_active[i] = false;
     } else {
       if (!ina_high_active[i] &&
           voltage > thresholds.tripVolts(i, ThresholdStore::ALARM_HIGH))
         ina_high_active[i] = true;
       if (ina_high_active[i] &&
           voltage <= thresholds.clearVolts(i, ThresholdStore::ALARM_HIGH))
         ina_high_active[i] = false;
     }

     char msg_high[80];
     snprintf(msg_high, sizeof(msg_high), "INA3221 CH%d HIGH: %.2fV",
              i + 2, (double)voltage);
     alertIf(high_enabled && ina_high_active[i], ina_high_alert[i],
             HIGH_PRI_ALERT, msg_high);
   }
   
    // ---- RAK13001 optocoupler input ----
    // Active LOW
#if defined(MESHCORE_SENSOR_RAK13001)
    bool input_active = thresholds.relayEnabled() && sensorIOInputActive();
#else
    bool input_active = false;
#endif

    alertIf(thresholds.relayEnabled() && input_active, opto_alert,
            HIGH_PRI_ALERT,
            "RAK13001 optocoupler ACTIVE");
}

  int querySeriesData(uint32_t start_secs_ago, uint32_t end_secs_ago, MinMaxAvg dest[], int max_num) override {
    if (max_num < 1) return 0;
    battery_data.calcMinMaxAvg(getRTCClock(), start_secs_ago, end_secs_ago, &dest[0], TELEM_CHANNEL_SELF, LPP_VOLTAGE);
    return 1;
  }


bool handleCustomCommand(uint32_t sender_timestamp,
                         char* command, char* reply) override {
    (void)sender_timestamp;

#if defined(RAK_SENSOR_IO_AUTO_INA)
    if (strcmp(command, "ina status") == 0) {
      snprintf(reply, 160, "power=%s channels=%u CH2%s CH3%s CH4%s",
               sensors.getPowerMonitorName(),
               (unsigned)sensors.getPowerMonitorChannels(),
               sensors.powerMonitorChannelAvailable(2) ? ":ok" : ":none",
               sensors.powerMonitorChannelAvailable(3) ? ":ok" : ":none",
               sensors.powerMonitorChannelAvailable(4) ? ":ok" : ":none");
      return true;
    }
#endif

    // Remote hardware diagnostic (not a stock MeshCore CLI command).
    // 0x60=BME280, 0x58=BMP280, 0x61=BME680; FF means no I2C response.
    if (strcmp(command, "bme status") == 0) {
      uint8_t id76 = readBoschChipId(0x76);
      uint8_t id77 = readBoschChipId(0x77);
#if defined(RAK_BOARD)
      snprintf(reply, 160, "BME 76=0x%02X 77=0x%02X pwrdir=%lu pwrout=%lu",
               (unsigned)id76, (unsigned)id77,
               (unsigned long)((NRF_P1->DIR >> 2) & 1UL),
               (unsigned long)((NRF_P1->OUT >> 2) & 1UL));
#else
      snprintf(reply, 160, "BME 76=0x%02X 77=0x%02X", (unsigned)id76, (unsigned)id77);
#endif
      return true;
    }
// set polling interval cli parsing
        if (strcmp(command, "interval") == 0 ||
            strcmp(command, "interval get") == 0) {
          snprintf(reply, 160, "interval=%lus",
                   (unsigned long)getSensorReadIntervalSecs());
          return true;
        }
        if (strcmp(command, "interval reset") == 0) {
          if (!interval_store.reset()) {
            strcpy(reply, "ERR interval flash save");
          } else {
            setSensorReadIntervalSecs(interval_store.seconds());
            snprintf(reply, 160, "OK interval=%lus saved",
                     (unsigned long)getSensorReadIntervalSecs());
          }
          return true;
        }
        if (strncmp(command, "interval set ", 13) == 0) {
          const char* text = command + 13;
          char* end = nullptr;
          unsigned long secs = strtoul(text, &end, 10);
          if (end == text || *end != '\0' ||
              secs < SensorIntervalStore::MIN_SECONDS ||
              secs > SensorIntervalStore::MAX_SECONDS) {
            strcpy(reply, "ERR interval range 5..3600 seconds");
          } else if (!interval_store.setSeconds((uint32_t)secs)) {
            strcpy(reply, "ERR interval flash save");
          } else {
            setSensorReadIntervalSecs(interval_store.seconds());
            snprintf(reply, 160, "OK interval=%lus saved",
                     (unsigned long)getSensorReadIntervalSecs());
          }
          return true;
        }
        if (strncmp(command, "interval", 8) == 0) {
          strcpy(reply, "ERR use interval [get|set N|reset]");
          return true;
        }

// -------- Persistent INA3221 thresholds --------
	if (sensorIOHandle(thresholds, command, reply, 160)) {
    		return true;
	}

    // Pass remaining commands to standard SensorMesh CLI
    return false;
  }
  /* ======================================================================= */
};

StdRNG fast_rng;
SimpleMeshTables tables;

MyMesh the_mesh(board, radio_driver, *new ArduinoMillis(), fast_rng, rtc_clock, tables);

static char command[160];

void setup() {
  Serial.begin(115200);
  delay(1000);

  radio_startup::beginBoard();
#ifdef MESHCORE_ESP32_LORA_OTA
  board_lora_ota::bootRecovery();
#endif
#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
  // Restore battery settings before radio startup. InternalFS.begin() is
  // idempotent; the normal IdentityStore setup below remains unchanged.
  if (InternalFS.begin()) {
    battery_guard.begin(&InternalFS);
  } else {
    Serial.println("Battery: unable to mount settings, using compiled defaults");
  }
  battery_guard.setMonitorPower(prepareBatteryMonitor);
  if (!battery_guard.externalSource()) battery_guard.waitForRecovery(radio_startup::feedStartupWatchdogs);
#endif

#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.begin();
#endif

#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
  radio_startup::beginRadio(qualifyExternalBattery, battery_guard.externalSource());
#else
  radio_startup::beginRadio();
#endif

#if defined(RAK_4631) && defined(RAK_SENSOR_IO_BME_FIX)
  // Power WisBlock sensors (and optional OLED) before their initialization.
  pinMode(WB_IO2, OUTPUT);
  digitalWrite(WB_IO2, HIGH);
  pinMode(WB_IO3, INPUT_PULLUP);
  delay(50);
#endif

#ifdef DISPLAY_CLASS
  if (display.begin()) {
#ifdef XIAO_S3_EXPANSION_OLED
    display_ready = true;
#endif
    display.startFrame();
    display.print("Please wait...");
    display.endFrame();
  }
#endif


  fast_rng.begin(radio_driver.getRngSeed());

  FILESYSTEM* fs;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  InternalFS.begin();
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
  if (!store.load("_main", the_mesh.self_id)) {
    MESH_DEBUG_PRINTLN("Generating new keypair");
    the_mesh.self_id = radio_new_identity();   // create new random identity
    int count = 0;
    while (count < 10 && (the_mesh.self_id.pub_key[0] == 0x00 || the_mesh.self_id.pub_key[0] == 0xFF)) {  // reserved id hashes
      the_mesh.self_id = radio_new_identity(); count++;
    }
    store.save("_main", the_mesh.self_id);
  }

  Serial.print("Sensor ID: ");
  mesh::Utils::printHex(Serial, the_mesh.self_id.pub_key, PUB_KEY_SIZE); Serial.println();

  command[0] = 0;

// Detect I2C sensors and perform GPS probing
  sensors.begin();

  // GPS/sensor probing must finish before restoring RAK13001 GPIO state.
  // beginThresholds restores both voltage alarm settings and relay state.
  the_mesh.beginThresholds(fs);
  the_mesh.beginInterval(fs);
  the_mesh.begin(fs);

#ifdef DISPLAY_CLASS
#ifdef XIAO_S3_EXPANSION_OLED
  if (display_ready)
#endif
  ui_task.begin(the_mesh.getNodePrefs(), FIRMWARE_BUILD_DATE, FIRMWARE_VERSION, "< Sensor >");
#endif

  // send out initial zero hop Advertisement to the mesh
#if ENABLE_ADVERT_ON_BOOT == 1
  the_mesh.sendSelfAdvertisement(16000, false);
#endif

  board.onBootComplete();
}

void loop() {
  int len = strlen(command);
  // `command` must stay NUL-terminated within its bounds. If it ever isn't,
  // strlen() above can return >= sizeof(command) and the loop below would then
  // index past the buffer, so clamp defensively.
  if (len >= (int)sizeof(command)) {
    command[0] = 0;
    len = 0;
  }
  while (Serial.available() && len < (int)sizeof(command)-1) {
    char c = Serial.read();
    if (c != '\n') {
      command[len++] = c;
      command[len] = 0;
    }
    Serial.print(c);
  }
  if (len == sizeof(command)-1) {  // buffer full: treat as a completed line
    command[sizeof(command)-2] = '\r';  // place end-of-line marker inside the buffer
    command[sizeof(command)-1] = 0;     // keep the buffer NUL-terminated
  }

  if (len > 0 && command[len - 1] == '\r') {  // received complete line
    command[len - 1] = 0;  // replace newline with C string null terminator
    char reply[160] = {};
    the_mesh.handleCommand(NULL, 0, command, reply);  // NOTE: there is no sender_timestamp via serial!
    if (reply[0]) {
      Serial.print("  -> "); Serial.println(reply);
    }

    command[0] = 0;  // reset command buffer
  }

  board.loop();   // let the board feed its watchdog, run periodic housekeeping
#if defined(RUNTIME_BATTERY_PROTECTION) && defined(NRF52_POWER_MANAGEMENT) && !defined(ETHERNET_ENABLED)
  battery_guard.poll();  // performs a low-voltage SYSTEMOFF only after 3 confirmed ADC reads
#endif

  the_mesh.loop();
  sensors.loop();
#ifdef DISPLAY_CLASS
#ifdef XIAO_S3_EXPANSION_OLED
  if (display_ready)
#endif
  ui_task.loop();
#endif
  rtc_clock.tick();
#ifdef HAS_EXTERNAL_WATCHDOG
  external_watchdog.loop();
#endif
}

#endif // MESHCORE_LORA_OTA_SENDER
