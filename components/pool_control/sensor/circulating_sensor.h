#pragma once

#include "../pool_control.h"

#include "esphome/core/component.h"
#include "esphome/components/sensor/sensor.h"

namespace esphome::pool_control {

/// Passes on another sensor's readings only while a pump has been running long enough for
/// the water at an inline probe to be pool water, and keeps its last value otherwise. A
/// source that reports no value (NaN) while the water circulates is passed on as no value.
class CirculatingSensor final : public sensor::Sensor, public Component {
 public:
  void setup() override;
  void dump_config() override;

  void set_source(sensor::Sensor *source) { this->source_ = source; }
  void set_pump(Pump *pump) { this->pump_ = pump; }
  void set_settle_time(uint32_t ms) { this->settle_time_ms_ = ms; }

 protected:
  sensor::Sensor *source_{nullptr};
  Pump *pump_{nullptr};
  uint32_t settle_time_ms_{60000};
};

}  // namespace esphome::pool_control
