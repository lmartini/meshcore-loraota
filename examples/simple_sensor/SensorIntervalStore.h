#pragma once

// Persistent sensor sampling interval for MeshCore v1.18.0 simple_sensor.
// Include AFTER SensorMesh.h (defines FILESYSTEM and File).
// Separate files leave ThresholdStore.h v1 and its saved alarms untouched.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

class SensorIntervalStore {
public:
  static constexpr uint32_t MIN_SECONDS = 5;
  static constexpr uint32_t MAX_SECONDS = 3600;

  // Returns true if a valid saved setting was loaded.
  // If no saved value exists, use compile-time defaultSeconds instead.
  bool begin(FILESYSTEM* fs, uint32_t defaultSeconds) {
    fs_ = fs;
    active_slot_ = -1;
    default_seconds_ = valid(defaultSeconds) ? defaultSeconds : 60;
    seconds_ = default_seconds_;
    sequence_ = 0;

    Record a{}, b{};
    const bool va = readSlot(0, a);
    const bool vb = readSlot(1, b);
    if (!va && !vb) return false;

    active_slot_ = (va && vb) ? ((int32_t)(b.sequence - a.sequence) > 0 ? 1 : 0)
                                : (vb ? 1 : 0);
    const Record& chosen = active_slot_ == 1 ? b : a;
    seconds_ = chosen.seconds;
    sequence_ = chosen.sequence;
    return true;
  }

  uint32_t seconds() const { return seconds_; }
  uint32_t defaultSeconds() const { return default_seconds_; }
  static bool valid(uint32_t seconds) {
    return seconds >= MIN_SECONDS && seconds <= MAX_SECONDS;
  }

  // Commit a new value to the alternate file; update RAM only after verifying it.
  bool setSeconds(uint32_t seconds) {
    if (!fs_ || !valid(seconds)) return false;

    Record next{};
    next.magic = MAGIC;
    next.version = VERSION;
    next.sequence = sequence_ + 1;
    next.seconds = seconds;
    next.checksum = checksum(next);

    const int target = active_slot_ == 0 ? 1 : 0;
    const char* filename = path(target);
    if (fs_->exists(filename) && !fs_->remove(filename)) return false;
#if defined(ESP32) || defined(RP2040_PLATFORM)
    File f = fs_->open(filename, "w");
#else
    File f = fs_->open(filename, FILE_O_WRITE);
#endif
    if (!f) return false;
    bool ok = f.write(reinterpret_cast<const uint8_t*>(&next), sizeof(next))
              == sizeof(next);
    f.close();
    if (!ok) return false;

    Record verified{};
    if (!readSlot(target, verified) ||
        memcmp(&verified, &next, sizeof(next)) != 0) return false;

    seconds_ = seconds;
    sequence_ = next.sequence;
    active_slot_ = target;
    return true;
  }

  bool reset() { return setSeconds(default_seconds_); }

private:
  struct Record {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    uint32_t seconds;
    uint32_t checksum;
  };
  static_assert(sizeof(Record) == 20, "Unexpected SensorIntervalStore layout");

  static constexpr uint32_t MAGIC = 0x494E5431UL;  // INT1
  static constexpr uint32_t VERSION = 1;
  FILESYSTEM* fs_ = nullptr;
  uint32_t seconds_ = 60;
  uint32_t default_seconds_ = 60;
  uint32_t sequence_ = 0;
  int active_slot_ = -1;

  static const char* path(int slot) {
    return slot ? "/intv1.bin" : "/intv0.bin";
  }
  static uint32_t checksum(const Record& rec) {
    const uint8_t* data = reinterpret_cast<const uint8_t*>(&rec);
    uint32_t hash = 2166136261UL;
    for (size_t i = 0; i < offsetof(Record, checksum); ++i) {
      hash = (hash ^ data[i]) * 16777619UL;
    }
    return hash;
  }
  static bool validRecord(const Record& rec) {
    return rec.magic == MAGIC && rec.version == VERSION &&
           valid(rec.seconds) && rec.checksum == checksum(rec);
  }
  bool readSlot(int slot, Record& result) {
    if (!fs_ || !fs_->exists(path(slot))) return false;
#if defined(ESP32) || defined(RP2040_PLATFORM)
    File f = fs_->open(path(slot), "r");
#else
    File f = fs_->open(path(slot), FILE_O_READ);
#endif
    if (!f) return false;
    bool ok = f.size() == sizeof(result) &&
              f.read(reinterpret_cast<uint8_t*>(&result), sizeof(result)) == sizeof(result);
    f.close();
    return ok && validRecord(result);
  }
};
