#include "free_chlorine_sensor.h"

#include <cmath>

#include "esphome/core/log.h"

namespace esphome::pool_control {

ESPHOME_LOG_TAG(TAG, "pool_control.sensor");

// NaN until the sensor has published
static float reading(const sensor::Sensor *sensor) { return sensor->has_state() ? sensor->state : NAN; }

void FreeChlorineSensor::setup() {
  // The estimate is worked out in loop(), not in the sources' callbacks. Readings that
  // arrive in the same pass of the main loop give one estimate; sources that publish in
  // different passes, as separate sensors usually do, give one each.
  auto changed = [this](float) { this->enable_loop(); };
  this->orp_sensor_->add_on_state_callback(changed);
  this->ph_sensor_->add_on_state_callback(changed);
  if (this->temperature_sensor_ != nullptr)
    this->temperature_sensor_->add_on_state_callback(changed);
}

void FreeChlorineSensor::loop() {
  this->disable_loop();
  const float temperature =
      this->temperature_sensor_ != nullptr ? reading(this->temperature_sensor_) : DEFAULT_WATER_TEMPERATURE;
  const float estimate =
      estimate_free_chlorine(reading(this->orp_sensor_), reading(this->ph_sensor_), temperature, this->model_);
  // NaN: a reading is missing or cannot be right. Say so once, and not before there has
  // been an estimate to withdraw.
  if (std::isnan(estimate) && (!this->has_state() || std::isnan(this->state)))
    return;
  this->publish_state(estimate);
}

void FreeChlorineSensor::dump_config() {
  LOG_SENSOR("", "Pool Control Estimated Free Chlorine", this);
  ESP_LOGCONFIG(TAG,
                "  ORP Sensor: '%s'\n"
                "  pH Sensor: '%s'\n"
                "  Cyanuric Acid: %.0f ppm\n"
                "  Reference ORP: %.0f mV\n"
                "  Slope: %.0f mV",
                LOG_STR_ARG(this->orp_sensor_->get_log_name()), LOG_STR_ARG(this->ph_sensor_->get_log_name()),
                this->model_.cyanuric_acid, this->model_.reference_orp, this->model_.slope);
  if (this->temperature_sensor_ != nullptr) {
    ESP_LOGCONFIG(TAG, "  Temperature Sensor: '%s'", LOG_STR_ARG(this->temperature_sensor_->get_log_name()));
  } else {
    ESP_LOGCONFIG(TAG, "  Temperature: %.0f °C (no sensor)", DEFAULT_WATER_TEMPERATURE);
  }
}

}  // namespace esphome::pool_control
