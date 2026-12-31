#pragma once

// The occupancy logic of bed_sensor. Nothing in this file or in bed_core.cpp touches hardware
// or includes an ESPHome header, so all of it is unit tested on a desktop (see
// tests/components/bed_sensor).

#include <cstdint>

namespace esphome::bed_sensor {

/// The raw ADC reading of a side with no one on it.
static constexpr float EMPTY_VALUE = 1024.0f;
/// A side is occupied above this percentage of pressure.
static constexpr float SIDE_THRESHOLD = 75.0f;
/// Both sides above this, and neither occupied, means someone is in the middle.
static constexpr float SOMEONE_THRESHOLD = 40.0f;

/// What the status text sensor shows.
enum class Status : uint8_t { EMPTY, SIDE_ONE, SIDE_TWO, BOTH, SOMEONE };

struct Occupancy {
  float side_one_percent;
  float side_two_percent;
  bool side_one;
  bool side_two;
  bool someone;
  int count;
  Status status;
};

/// The most vacant readings in a row that can be required.
static constexpr uint8_t MAX_VACANT_READINGS = 10;

/// Keeps the highest pressure (the lowest raw reading) of a side's latest readings, so a side
/// only becomes vacant after that many vacant readings in a row but is occupied at once.
class PressureHold {
 public:
  /// How many readings to hold, 1 (no holding) to MAX_VACANT_READINGS.
  void set_size(uint8_t size);
  /// Add a raw reading and return the one to evaluate.
  float add(float value);

 protected:
  float values_[MAX_VACANT_READINGS]{};
  uint8_t size_{1};
  uint8_t count_{0};
  uint8_t next_{0};
};

/// The pressure on a side in percent, from its raw ADC reading: 0 at EMPTY_VALUE, 100 at 0.
float pressure_percent(float value);

/// Decide who is in bed from the latest raw reading of each side.
Occupancy evaluate(float side_one_value, float side_two_value);

}  // namespace esphome::bed_sensor
