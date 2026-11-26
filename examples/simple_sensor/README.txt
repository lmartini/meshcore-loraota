MeshCore v1.18.0 / RAK4631 Simple Sensor -- repaired source bundle
2026-10-29

SOURCE
  main.cpp was repaired from the exact main.cpp you uploaded.
  ThresholdStore.h and SensorIntervalStore.h come from the previous persistence
  packages, while SensorIOCommands.h is the tested r2 handler with improved
  relay-state restoration logic.

WHAT WAS FIXED
  1. Added the missing closing brace for MyMesh::handleCustomCommand().
  2. Removed obsolete monitor_ina[3] (settings now come from ThresholdStore).
  3. Moved the boot relay diagnostic out of setup before the saved state was
     restored (misleading because relay GPIO had not been initialized).
  4. Calls beginThresholds() AFTER sensors.begin(), then beginInterval().
  5. Gate optocoupler alarms on relayEnabled(), so uninstalled RAK13001
     hardware cannot cause spurious alerts.
  6. Improved SensorIOCommands.h to put the desired relay level on the GPIO
     latch BEFORE changing its direction and powering the relay. This limits
     an unnecessary GPIO LOW pulse on saved ON restoration.
  7. Added querySeriesData() max_num guard, zero-initialize local reply,
     and initialized CLI channel index before parsing.

FILES TO REPLACE
  examples/simple_sensor/main.cpp
  examples/simple_sensor/ThresholdStore.h
  examples/simple_sensor/SensorIOCommands.h
  examples/simple_sensor/SensorIntervalStore.h

DO NOT REPLACE YOUR LOCAL SensorMesh.h OR SensorMesh.cpp.
  They have your earlier runtime sensor-interval modifications; this archive
  intentionally doesn't overwrite them. Both MUST provide:
    getSensorReadIntervalSecs(), setSensorReadIntervalSecs(),
    _sensor_read_interval_secs and runtime loop comparison.

INSTALL ON FEDORA USING tcsh
  cd ~/MeshCore
  mkdir -p /tmp/meshcore-sensor-fixed
  unzip -o ~/Downloads/MeshCore_RAK4631_Sensor_Fixed.zip -d /tmp/meshcore-sensor-fixed

  cp examples/simple_sensor/main.cpp examples/simple_sensor/main.cpp.before-fix
  cp examples/simple_sensor/ThresholdStore.h examples/simple_sensor/ThresholdStore.h.before-fix
  cp examples/simple_sensor/SensorIOCommands.h examples/simple_sensor/SensorIOCommands.h.before-fix
  cp examples/simple_sensor/SensorIntervalStore.h examples/simple_sensor/SensorIntervalStore.h.before-fix

  cp /tmp/meshcore-sensor-fixed/main.cpp examples/simple_sensor/main.cpp
  cp /tmp/meshcore-sensor-fixed/ThresholdStore.h examples/simple_sensor/ThresholdStore.h
  cp /tmp/meshcore-sensor-fixed/SensorIOCommands.h examples/simple_sensor/SensorIOCommands.h
  cp /tmp/meshcore-sensor-fixed/SensorIntervalStore.h examples/simple_sensor/SensorIntervalStore.h

  grep -n '_sensor_read_interval_secs' examples/simple_sensor/SensorMesh.h examples/simple_sensor/SensorMesh.cpp
  grep -n 'MAX_CONCURRENT_ALERTS' examples/simple_sensor/SensorMesh.h

  ~/.venvs/meshcore/bin/pio run -e RAK_4631_sensor

CHECKS
  * Your sensor build still needs flags to use the INA3221 at 0x40 and
    disable the competing INA219 at 0x40, as in your working configuration.
  * Your earlier GPS workaround excluding WB_IO4 is still needed to avoid
    transient relay switching during GPS probing on boot.
  * MAX_CONCURRENT_ALERTS should be >= 9, preferably 10, for all
    battery, six INA3221, and optocoupler alarms.
  * Saved files /thresh0.bin, /thresh1.bin, /intv0.bin, /intv1.bin are not
    intentionally formatted, renamed or erased by these source changes.

TEST IN MESHY AFTER FLASH
  interval get
  threshold get 2
  threshold list
  relay status
  relay enable  (if previously disabled)
  relay on
  relay diag
  reboot
  (reconnect and authenticate)
  relay status
  threshold get 2
  interval get

VALIDATION PERFORMED
  * main.cpp passes g++ -std=gnu++17 -Wall -Wextra -Werror -fsyntax-only
    against an API stub representing the public v1.18.0 SensorMesh interface.
  * ThresholdStore / SensorIntervalStore / SensorIOCommands pass native
    tests for limits, enable flags, persistence across a recreated store,
    relay enable/on/off, and threshold reset preserving relay state.
  * This is NOT a full PlatformIO compile of your modified MeshCore tree;
    a full build must still run on your Fedora machine.

RELAY SAFETY
  Restoring a saved ON command after a reboot does not keep the physical
  contacts continuously closed through the reboot. Power and GPS probing
  can still produce transient state changes. Test with loads disconnected.
