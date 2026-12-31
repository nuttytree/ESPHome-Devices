#include "bed_sensor.h"

#include "esphome/core/log.h"

namespace esphome::bed_sensor {

ESPHOME_LOG_TAG(TAG, "bed.sensor");

void BedSensor::setup() {
  // Ensure outputs start in a known state
  this->side_one_output_->set_state(false);
  this->side_two_output_->set_state(false);
}

void BedSensor::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Bed Sensor:\n"
                "  Side One: %s\n"
                "  Side Two: %s\n"
                "  Vacant Readings: %u",
                this->side_one_name_, this->side_two_name_, this->vacant_readings_);
}

void BedSensor::update() {
  if (!this->last_updated_side_one_) {
    this->side_two_output_->set_state(false);
    this->side_one_output_->set_state(true);
    this->adc_sensor_->update();
    const float value = this->adc_sensor_->state;
    this->side_one_value_ = this->side_one_hold_.add(value);
    ESP_LOGV(TAG, "Side one value: %f", value);
    if (this->side_one_value_sensor_ != nullptr) {
      this->side_one_value_sensor_->publish_state(value);
    }
    this->last_updated_side_one_ = true;
  } else {
    this->side_one_output_->set_state(false);
    this->side_two_output_->set_state(true);
    this->adc_sensor_->update();
    const float value = this->adc_sensor_->state;
    this->side_two_value_ = this->side_two_hold_.add(value);
    ESP_LOGV(TAG, "Side two value: %f", value);
    if (this->side_two_value_sensor_ != nullptr) {
      this->side_two_value_sensor_->publish_state(value);
    }
    this->last_updated_side_one_ = false;
  }

  const Occupancy occupancy = evaluate(this->side_one_value_, this->side_two_value_);
  ESP_LOGV(TAG, "Side one percent: %f", occupancy.side_one_percent);
  ESP_LOGV(TAG, "Side one state: %d", occupancy.side_one);
  ESP_LOGV(TAG, "Side two percent: %f", occupancy.side_two_percent);
  ESP_LOGV(TAG, "Side two state: %d", occupancy.side_two);

#ifdef USE_BINARY_SENSOR
  if (this->side_one_binary_sensor_ != nullptr) {
    this->side_one_binary_sensor_->publish_state(occupancy.side_one);
  }
  if (this->side_two_binary_sensor_ != nullptr) {
    this->side_two_binary_sensor_->publish_state(occupancy.side_two);
  }
  if (this->someone_binary_sensor_ != nullptr) {
    this->someone_binary_sensor_->publish_state(occupancy.someone);
  }
#endif

  if (this->count_sensor_ != nullptr) {
    this->count_sensor_->publish_state(occupancy.count);
  }

#ifdef USE_TEXT_SENSOR
  if (this->status_text_sensor_ != nullptr) {
    switch (occupancy.status) {
      case Status::EMPTY:
        this->status_text_sensor_->publish_state("Empty");
        break;
      case Status::BOTH:
        this->status_text_sensor_->publish_state(this->combined_name_);
        break;
      case Status::SIDE_ONE:
        this->status_text_sensor_->publish_state(this->side_one_name_);
        break;
      case Status::SIDE_TWO:
        this->status_text_sensor_->publish_state(this->side_two_name_);
        break;
      case Status::SOMEONE:
        this->status_text_sensor_->publish_state(this->someone_name_);
        break;
    }
  }
#endif
}

}  // namespace esphome::bed_sensor
