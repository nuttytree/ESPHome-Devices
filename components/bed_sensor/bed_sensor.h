#pragma once

#include "bed_core.h"

#include "esphome/core/component.h"
#include "esphome/core/defines.h"

#include "esphome/components/adc/adc_sensor.h"
#include "esphome/components/output/binary_output.h"
#include "esphome/components/sensor/sensor.h"
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

namespace esphome::bed_sensor {

class BedSensor final : public PollingComponent {
  SUB_SENSOR(side_one_value)
  SUB_SENSOR(side_two_value)
  SUB_SENSOR(count)
#ifdef USE_BINARY_SENSOR
  SUB_BINARY_SENSOR(side_one)
  SUB_BINARY_SENSOR(side_two)
  SUB_BINARY_SENSOR(someone)
#endif
#ifdef USE_TEXT_SENSOR
  SUB_TEXT_SENSOR(status)
#endif

 public:
  void set_adc_sensor(adc::ADCSensor *adc_sensor) { this->adc_sensor_ = adc_sensor; }

  void set_side_one_output(output::BinaryOutput *side_one_output) { this->side_one_output_ = side_one_output; }
  void set_side_one_name(const char *side_one_name) { this->side_one_name_ = side_one_name; }

  void set_side_two_output(output::BinaryOutput *side_two_output) { this->side_two_output_ = side_two_output; }
  void set_side_two_name(const char *side_two_name) { this->side_two_name_ = side_two_name; }

  void set_someone_name(const char *someone_name) { this->someone_name_ = someone_name; }
  void set_combined_name(const char *combined_name) { this->combined_name_ = combined_name; }

  void set_vacant_readings(uint8_t vacant_readings) {
    this->vacant_readings_ = vacant_readings;
    this->side_one_hold_.set_size(vacant_readings);
    this->side_two_hold_.set_size(vacant_readings);
  }

  void setup() override;
  void dump_config() override;
  void update() override;

 protected:
  adc::ADCSensor *adc_sensor_{nullptr};

  output::BinaryOutput *side_one_output_{nullptr};
  const char *side_one_name_{nullptr};

  output::BinaryOutput *side_two_output_{nullptr};
  const char *side_two_name_{nullptr};

  const char *someone_name_{nullptr};

  const char *combined_name_{nullptr};
  PressureHold side_one_hold_;
  PressureHold side_two_hold_;
  // The held readings, which the occupancy is based on
  float side_one_value_{EMPTY_VALUE};
  float side_two_value_{EMPTY_VALUE};
  uint8_t vacant_readings_{1};
  bool last_updated_side_one_{false};
};

}  // namespace esphome::bed_sensor
