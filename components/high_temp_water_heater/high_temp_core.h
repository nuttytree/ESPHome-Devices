#pragma once

// The control logic of high_temp_water_heater. Nothing in this file or in high_temp_core.cpp
// includes an ESPHome header, so all of it is unit tested on a desktop (see
// tests/components/high_temp_water_heater).

#include <cstdint>

namespace esphome::high_temp_water_heater {

/// NaN-safe, rounding-tolerant float comparison. Two NaNs are equal; NaN never equals a number.
/// The ~0.1 °C (~0.18 °F) tolerance absorbs protocol quantization and unit-conversion rounding
/// without masking real temperature changes.
bool floats_equal(float a, float b);

/// The temperature the controller acts on, in °C: the sensor reading converted from °F when
/// `is_fahrenheit`, plus `offset` (°C). A NaN reading stays NaN.
float monitored_temperature(float sensor_reading, bool is_fahrenheit, float offset);

/// What the controller decided this pass.
enum class ControlState : uint8_t {
  /// The monitored or target temperature is not known yet: leave the source alone.
  WAITING,
  /// Our mode is OFF: the source must be off.
  OFF,
  /// Our target equals the source's own target, so the source regulates itself: give it our mode.
  MIRROR,
  /// Bang-bang control, calling for heat: give the source our mode.
  HEATING,
  /// Bang-bang control, not calling for heat: the source must be off.
  IDLE,
};

struct ControlInputs {
  /// Our operation mode is OFF.
  bool off;
  /// Our target temperature, °C (NaN until known).
  float target;
  /// The source's own target temperature, °C.
  float source_target;
  /// The monitored temperature, °C (NaN until known).
  float monitored;
  /// Heating starts at or below target - dead_band.
  float dead_band;
  /// Heating stops at or above target + over_run.
  float over_run;
};

/// Decide what to do with the source. `heating_active` is the bang-bang latch, carried between
/// calls: it is updated in place, and cleared whenever bang-bang control is not in use.
ControlState decide(const ControlInputs &in, bool &heating_active);

/// Whether a state turns the source on (with our mode) rather than off. WAITING leaves it alone,
/// so it is neither: check for it first.
inline bool source_follows_mode(ControlState state) {
  return state == ControlState::MIRROR || state == ControlState::HEATING;
}

}  // namespace esphome::high_temp_water_heater
