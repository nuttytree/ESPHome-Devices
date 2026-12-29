#pragma once

// The decision logic of econet_zone_control. Nothing in this file or in zone_core.cpp includes
// an ESPHome header, so all of it is unit tested on a desktop (see
// tests/components/econet_zone_control). econet_zone_control.cpp reads the zones and the econet
// datapoints, asks this code what to do and writes the answers back.
//
// Time is a 64-bit millisecond count (millis_64()) that never wraps.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace esphome::econet_zone_control {

inline float fahrenheit_to_celsius(float f) { return (f - 32.0f) * 5.0f / 9.0f; }
inline float celsius_to_fahrenheit(float c) { return c * 9.0f / 5.0f + 32.0f; }

/// What the operating mode datapoint reports the equipment is doing.
enum class OperatingAction : uint8_t { IDLE, HEATING, COOLING, FAN };

/// Classify the operating mode datapoint's text. "Off" wins over every other keyword, and text
/// that matches none of them is idle.
OperatingAction action_from_operating_mode(const std::string &state);

/// The climate action as far as the fan logic cares: off, idle (idle or fan only) or active.
enum class ActionClass : uint8_t { OFF, IDLE, ACTIVE };

/// What to forget when the climate action changes.
enum class LockReset : uint8_t {
  NONE,
  ALL,       ///< Leaving idle for an active state: re-pick zones and speed on the next idle.
  DEBOUNCE,  ///< Entering idle from an active state: write the next speed straight away.
};

LockReset lock_reset_for_transition(ActionClass from, ActionClass to);

/// Averages the values that are not NaN. The average of nothing is NaN.
class NanAverage {
 public:
  void add(float value) {
    if (!std::isnan(value)) {
      this->sum_ += value;
      this->count_++;
    }
  }
  float result() const { return (this->count_ > 0) ? (this->sum_ / this->count_) : NAN; }

 protected:
  float sum_{0.0f};
  int count_{0};
};

/// True when a newly computed average differs from the published one. Two NaNs are equal.
inline bool average_changed(float computed, float published) {
  return computed != published && !(std::isnan(computed) && std::isnan(published));
}

/// True when a target from the primary zone (°C) should replace the published one (°C).
inline bool target_changed(float computed_c, float published_c) {
  return std::isnan(published_c) || std::abs(computed_c - published_c) > 0.05f;
}

/// True when a secondary zone's target (°F) has to be rewritten to the primary's (°F).
inline bool zone_target_out_of_sync(float zone_f, float primary_f) {
  return !std::isnan(primary_f) && (std::isnan(zone_f) || std::abs(zone_f - primary_f) >= 0.1f);
}

/// True when a zone's reported fan mode (-1 = not reported yet) already equals the target.
inline bool fan_mode_matches(int16_t reported, uint8_t target) {
  return reported >= 0 && static_cast<uint8_t>(reported) == target;
}

struct FanModeEntry {
  float minimum_temperature_delta;
  uint8_t id;
};

/// The fan mode of the entry with the highest minimum delta that is still <= delta, or the
/// automatic mode when no entry qualifies.
uint8_t select_fan_mode(float delta, const FanModeEntry *begin, const FanModeEntry *end, uint8_t automatic_fan_mode);

/// Indexes of the coldest and hottest of count zones, the first one on a tie. Returns false
/// when there are no zones.
template<typename TemperatureOf>
bool find_extreme_zones(size_t count, TemperatureOf temperature_of, size_t &min_index, size_t &max_index) {
  if (count == 0)
    return false;
  min_index = 0;
  max_index = 0;
  for (size_t i = 1; i < count; i++) {
    float temperature = temperature_of(i);
    if (temperature < temperature_of(min_index))
      min_index = i;
    if (temperature > temperature_of(max_index))
      max_index = i;
  }
  return true;
}

/// The timing state of the idle fan logic: which zones are locked in as coldest and hottest,
/// and the debounce on fan speed changes.
class FanLocks {
 public:
  static constexpr size_t NO_ZONE = SIZE_MAX;
  static constexpr uint64_t ZONE_LOCK_MS = 15ull * 60ull * 1000ull;
  static constexpr uint64_t FAN_MODE_LOCK_MS = 5ull * 60ull * 1000ull;

  /// True while the locked zones are to be used instead of a fresh scan.
  bool zones_locked(uint64_t now) const {
    return this->min_zone_ != NO_ZONE && this->max_zone_ != NO_ZONE && now < this->zone_lock_until_;
  }
  /// Lock in the given zones for ZONE_LOCK_MS. Returns true when they differ from the last ones.
  bool lock_zones(size_t min_zone, size_t max_zone, uint64_t now);

  enum class Debounce : uint8_t {
    FIRST,      ///< Nothing written since boot or a reset; the speed is taken as is.
    UNCHANGED,  ///< The speed has not changed.
    DEFERRED,   ///< The speed changed too soon after the last change; the last one is kept.
    CHANGED,    ///< The speed changed and the debounce had run out.
  };
  /// Run a wanted fan mode through the debounce. Returns what happened; the fan mode to write
  /// is last_fan_mode() afterwards.
  Debounce debounce(uint8_t fan_mode, uint64_t now);

  /// Forget the locked zones and the fan speed.
  void reset() {
    this->min_zone_ = NO_ZONE;
    this->max_zone_ = NO_ZONE;
    this->zone_lock_until_ = 0;
    this->reset_debounce();
  }
  /// Forget the fan speed only, so the next one is written straight away.
  void reset_debounce() {
    this->fan_mode_written_ = false;
    this->fan_mode_lock_until_ = 0;
  }
  void apply(LockReset reset) {
    if (reset == LockReset::ALL) {
      this->reset();
    } else if (reset == LockReset::DEBOUNCE) {
      this->reset_debounce();
    }
  }

  size_t min_zone() const { return this->min_zone_; }
  size_t max_zone() const { return this->max_zone_; }
  uint64_t zone_lock_until() const { return this->zone_lock_until_; }
  /// False until a fan mode has gone through the debounce since boot or a reset.
  bool has_fan_mode() const { return this->fan_mode_written_; }
  /// The last fan mode written; only meaningful when has_fan_mode().
  uint8_t last_fan_mode() const { return this->last_fan_mode_; }
  uint64_t fan_mode_lock_until() const { return this->fan_mode_lock_until_; }

 protected:
  size_t min_zone_{NO_ZONE};
  size_t max_zone_{NO_ZONE};
  uint64_t zone_lock_until_{0};
  uint64_t fan_mode_lock_until_{0};  ///< Do not change the fan mode before this timestamp.
  uint8_t last_fan_mode_{0};         ///< Last fan mode written, when fan_mode_written_.
  /// Kept apart from last_fan_mode_ because every uint8 is a valid fan mode.
  bool fan_mode_written_{false};
};

}  // namespace esphome::econet_zone_control
