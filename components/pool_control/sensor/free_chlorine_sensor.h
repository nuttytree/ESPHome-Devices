#pragma once

#include "chlorine_core.h"

#include "esphome/core/component.h"
#include "esphome/components/sensor/sensor.h"

namespace esphome::pool_control {

/// Estimates free chlorine from an ORP sensor, a pH sensor and, optionally, a water
/// temperature sensor: see chlorine_core.cpp for the model and its limits.
///
/// It is an estimate for a person to read and is never a control input: nothing in
/// pool_control reads it.
class FreeChlorineSensor final : public sensor::Sensor, public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;

  void set_orp_sensor(sensor::Sensor *sensor) { this->orp_sensor_ = sensor; }
  void set_ph_sensor(sensor::Sensor *sensor) { this->ph_sensor_ = sensor; }
  void set_temperature_sensor(sensor::Sensor *sensor) { this->temperature_sensor_ = sensor; }
  void set_cyanuric_acid(float ppm) { this->model_.cyanuric_acid = ppm; }
  void set_reference_orp(float mv) { this->model_.reference_orp = mv; }
  void set_slope(float mv) { this->model_.slope = mv; }

 protected:
  sensor::Sensor *orp_sensor_{nullptr};
  sensor::Sensor *ph_sensor_{nullptr};
  sensor::Sensor *temperature_sensor_{nullptr};
  ChlorineModel model_;
};

}  // namespace esphome::pool_control
