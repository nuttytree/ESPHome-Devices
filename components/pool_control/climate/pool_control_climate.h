#pragma once

#include "../pool_control.h"

#include "esphome/core/component.h"
#include "esphome/components/climate/climate.h"

namespace esphome::pool_control {

/// The thermostat face of a heater. It holds no logic: it passes the mode and target to the
/// heater and shows what the heater reports.
class PoolControlClimate final : public climate::Climate, public Component, public Parented<Heater> {
 public:
  void setup() override;
  void dump_config() override;
  // After the hub, so the heater is set up before the restored mode and target reach it.
  float get_setup_priority() const override { return setup_priority::DATA - 1.0f; }

  void set_default_target_temperature(float temperature) { this->default_target_temperature_ = temperature; }

 protected:
  void control(const climate::ClimateCall &call) override;
  climate::ClimateTraits traits() override;
  /// Take over the heater's temperature and state. Returns true if anything changed.
  bool sync_();

  float default_target_temperature_{26.6667f};
};

}  // namespace esphome::pool_control
