#pragma once

#include <Mesh.h>
#include <helpers/SensorManager.h>
#include <helpers/sensors/LocationProvider.h>

class EnvironmentSensorManager : public SensorManager {
protected:
  static const int MAX_ACTIVE_SENSORS = 16;

  // Query function pointer + sub-channel index (for multi-channel sensors like INA3221).
  // Sub-channel is 0 for all single-output sensors.
  struct ActiveSensor {
    void    (*query)(uint8_t channel, uint8_t sub_channel, CayenneLPP& telemetry);
    uint8_t   sub_channel;
  };

  ActiveSensor _active_sensors[MAX_ACTIVE_SENSORS];
  int          _active_sensor_count = 0;
  uint8_t      next_available_channel = TELEM_CHANNEL_SELF + 1;

#if defined(RAK_SENSOR_IO_AUTO_INA)
  // 0=none, 1=INA219, 2=INA3221. Populated during begin().
  uint8_t _power_monitor_type = 0;
  uint8_t _power_monitor_channels = 0;
#endif
  bool     gps_detected = false;
  bool     gps_active = false;
  uint32_t gps_update_interval_sec = 1;

  #if ENV_INCLUDE_GPS
  LocationProvider* _location;
  void start_gps();
  void stop_gps();
  void initBasicGPS();
  #ifdef RAK_BOARD
  void rakGPSInit();
  bool gpsIsAwake(uint8_t ioPin);
  #endif
  #endif

 public:
#if defined(RAK_SENSOR_IO_AUTO_INA)
  uint8_t getPowerMonitorType() const { return _power_monitor_type; }
  const char* getPowerMonitorName() const {
    return _power_monitor_type == 2 ? "INA3221" :
           _power_monitor_type == 1 ? "INA219" : "none";
  }
  uint8_t getPowerMonitorChannels() const { return _power_monitor_channels; }
  // Channel 2 is the first power monitor channel; missing channels never
  // become valid just because CH2-CH4 are reserved in telemetry numbering.
  bool powerMonitorChannelAvailable(uint8_t ch) const {
    return ch >= 2 && ch < (uint8_t)(2 + _power_monitor_channels);
  }
#endif
  #if ENV_INCLUDE_GPS
  EnvironmentSensorManager(LocationProvider &location): _location(&location){};
  LocationProvider* getLocationProvider() { return _location; }
  bool isGPSDetected() const override { return gps_detected; }
  #else
  EnvironmentSensorManager(){};
  #endif
  bool handleDiagnosticCommand(const char* command, char* reply, size_t size) override;
  bool begin() override;
  bool querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) override;
  #if ENV_INCLUDE_GPS || defined(ENV_INCLUDE_BME680_BSEC)
  void loop() override;
  #endif
  int getNumSettings() const override;
  const char* getSettingName(int i) const override;
  const char* getSettingValue(int i) const override;
  bool setSettingValue(const char* name, const char* value) override;
};
