#include "high_temp_core.h"

#include <cmath>

namespace esphome::high_temp_water_heater {

bool floats_equal(float a, float b) {
  if (std::isnan(a) && std::isnan(b))
    return true;
  if (std::isnan(a) || std::isnan(b))
    return false;
  return std::abs(a - b) < 0.1f;
}

float monitored_temperature(float sensor_reading, bool is_fahrenheit, float offset) {
  float sensor_c =
      (is_fahrenheit && !std::isnan(sensor_reading)) ? (sensor_reading - 32.0f) * (5.0f / 9.0f) : sensor_reading;
  return sensor_c + offset;
}

ControlState decide(const ControlInputs &in, bool &heating_active) {
  // Without valid temperatures the source is left alone entirely. Forcing it OFF here would
  // override any manually-set state and stop heating from ever starting once the values arrive.
  if (std::isnan(in.monitored) || std::isnan(in.target))
    return ControlState::WAITING;

  if (in.off) {
    heating_active = false;
    return ControlState::OFF;
  }

  if (floats_equal(in.target, in.source_target)) {
    heating_active = false;
    return ControlState::MIRROR;
  }

  // Bang-bang: turn on when monitored drops to (target - dead_band), off when it rises to
  // (target + over_run).
  if (heating_active) {
    if (in.monitored >= in.target + in.over_run)
      heating_active = false;
  } else {
    if (in.monitored <= in.target - in.dead_band)
      heating_active = true;
  }
  return heating_active ? ControlState::HEATING : ControlState::IDLE;
}

}  // namespace esphome::high_temp_water_heater
