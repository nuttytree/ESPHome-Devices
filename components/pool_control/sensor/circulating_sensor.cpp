#include "circulating_sensor.h"

#include <cinttypes>
#include <cmath>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::pool_control {

ESPHOME_LOG_TAG(TAG, "pool_control.sensor");

void CirculatingSensor::setup() {
  this->source_->add_on_state_callback([this](float value) {
    if (!this->pump_->running() || this->pump_->running_for(millis_64()) < this->settle_time_ms_)
      return;
    // A source with no value while the water circulates has failed, and the value kept here
    // is no longer a reading of anything: say so once. While the pump is off a source is
    // not believed either way, so the last good value stays.
    if (std::isnan(value) && (!this->has_state() || std::isnan(this->state)))
      return;
    this->publish_state(value);
  });
}

void CirculatingSensor::dump_config() {
  LOG_SENSOR("", "Pool Control Circulating Sensor", this);
  ESP_LOGCONFIG(TAG,
                "  Pump: '%s'\n"
                "  Settle Time: %" PRIu32 " ms",
                this->pump_->get_name(), this->settle_time_ms_);
}

}  // namespace esphome::pool_control
