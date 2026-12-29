#include "pool_control_climate.h"

#include <cmath>

#include "esphome/core/log.h"

namespace esphome::pool_control {

ESPHOME_LOG_TAG(TAG, "pool_control.climate");

/// Smallest temperature change worth publishing, in °C.
static constexpr float PUBLISH_DELTA = 0.05f;

void PoolControlClimate::setup() {
  auto restore = this->restore_state_();
  if (restore.has_value()) {
    restore->to_call(this).perform();
  } else {
    this->mode = climate::CLIMATE_MODE_OFF;
    this->target_temperature = this->default_target_temperature_;
    this->parent_->set_heat(false);
    this->parent_->set_target_temperature(this->target_temperature);
    this->sync_();
    this->publish_state();
  }
  this->parent_->add_on_update_callback([this]() {
    if (this->sync_())
      this->publish_state();
  });
}

void PoolControlClimate::dump_config() {
  LOG_CLIMATE("", "Pool Control Climate", this);
  ESP_LOGCONFIG(TAG, "  Heater: '%s'", this->parent_->get_name());
  this->dump_traits_(TAG);
}

climate::ClimateTraits PoolControlClimate::traits() {
  auto traits = climate::ClimateTraits();
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE | climate::CLIMATE_SUPPORTS_ACTION);
  traits.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_HEAT});
  // 60 °F to 90 °F in 1 °F steps; the `visual:` options override these.
  traits.set_visual_min_temperature(15.5556f);
  traits.set_visual_max_temperature(32.2222f);
  traits.set_visual_target_temperature_step(0.5556f);
  traits.set_visual_current_temperature_step(0.1f);
  return traits;
}

void PoolControlClimate::control(const climate::ClimateCall &call) {
  if (auto mode = call.get_mode(); mode.has_value()) {
    this->mode = *mode;
    this->parent_->set_heat(this->mode == climate::CLIMATE_MODE_HEAT);
  }
  if (auto target = call.get_target_temperature(); target.has_value()) {
    this->target_temperature = *target;
    this->parent_->set_target_temperature(this->target_temperature);
  }
  this->sync_();
  this->publish_state();
}

bool PoolControlClimate::sync_() {
  bool changed = false;

  // The heater can leave heat mode on its own: stop all switches it off.
  const climate::ClimateMode mode = this->parent_->heat() ? climate::CLIMATE_MODE_HEAT : climate::CLIMATE_MODE_OFF;
  if (mode != this->mode) {
    this->mode = mode;
    changed = true;
  }

  climate::ClimateAction action = climate::CLIMATE_ACTION_IDLE;
  if (this->parent_->relay()) {
    action = climate::CLIMATE_ACTION_HEATING;
  } else if (this->mode == climate::CLIMATE_MODE_OFF) {
    action = climate::CLIMATE_ACTION_OFF;
  }
  if (action != this->action) {
    this->action = action;
    changed = true;
  }

  const float current = this->parent_->current_temperature();
  if (std::isnan(current) != std::isnan(this->current_temperature) ||
      (!std::isnan(current) && std::fabs(current - this->current_temperature) >= PUBLISH_DELTA)) {
    this->current_temperature = current;
    changed = true;
  }
  return changed;
}

}  // namespace esphome::pool_control
