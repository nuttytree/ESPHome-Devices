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
                "  Side Two: %s",
                this->side_one_name_, this->side_two_name_);
}

void BedSensor::update() {
  if (!this->last_updated_side_one_) {
    this->side_two_output_->set_state(false);
    this->side_one_output_->set_state(true);
    this->adc_sensor_->update();
    this->side_one_value_ = this->adc_sensor_->state;
    ESP_LOGV(TAG, "Side one value: %f", this->side_one_value_);
    if (this->side_one_value_sensor_ != nullptr) {
      this->side_one_value_sensor_->publish_state(this->side_one_value_);
    }
    this->last_updated_side_one_ = true;
  } else {
    this->side_one_output_->set_state(false);
    this->side_two_output_->set_state(true);
    this->adc_sensor_->update();
    this->side_two_value_ = this->adc_sensor_->state;
    ESP_LOGV(TAG, "Side two value: %f", this->side_two_value_);
    if (this->side_two_value_sensor_ != nullptr) {
      this->side_two_value_sensor_->publish_state(this->side_two_value_);
    }
    this->last_updated_side_one_ = false;
  }

  float side_one_percent = (1024 - this->side_one_value_) * 100 / 1024;
  ESP_LOGV(TAG, "Side one percent: %f", side_one_percent);
  bool side_one_in_bed = side_one_percent > 75;
  ESP_LOGV(TAG, "Side one state: %d", side_one_in_bed);

  float side_two_percent = (1024 - this->side_two_value_) * 100 / 1024;
  ESP_LOGV(TAG, "Side two percent: %f", side_two_percent);
  bool side_two_in_bed = side_two_percent > 75;
  ESP_LOGV(TAG, "Side two state: %d", side_two_in_bed);

  bool someone_in_bed = !side_one_in_bed && !side_two_in_bed && side_one_percent > 40 && side_two_percent > 40;
  int count = (side_one_in_bed ? 1 : 0) + (side_two_in_bed ? 1 : 0) + (someone_in_bed ? 1 : 0);

#ifdef USE_BINARY_SENSOR
  if (this->side_one_binary_sensor_ != nullptr) {
    this->side_one_binary_sensor_->publish_state(side_one_in_bed);
  }
  if (this->side_two_binary_sensor_ != nullptr) {
    this->side_two_binary_sensor_->publish_state(side_two_in_bed);
  }
  if (this->someone_binary_sensor_ != nullptr) {
    this->someone_binary_sensor_->publish_state(someone_in_bed);
  }
#endif

  if (this->count_sensor_ != nullptr) {
    this->count_sensor_->publish_state(count);
  }

#ifdef USE_TEXT_SENSOR
  if (this->status_text_sensor_ != nullptr) {
    if (count == 0) {
      this->status_text_sensor_->publish_state("Empty");
    } else if (count == 2) {
      this->status_text_sensor_->publish_state(this->combined_name_);
    } else if (side_one_in_bed) {
      this->status_text_sensor_->publish_state(this->side_one_name_);
    } else if (side_two_in_bed) {
      this->status_text_sensor_->publish_state(this->side_two_name_);
    } else {
      this->status_text_sensor_->publish_state(this->someone_name_);
    }
  }
#endif
}

}  // namespace esphome::bed_sensor
