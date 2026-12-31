#include "bed_core.h"

namespace esphome::bed_sensor {

void PressureHold::set_size(uint8_t size) {
  if (size < 1) {
    size = 1;
  } else if (size > MAX_VACANT_READINGS) {
    size = MAX_VACANT_READINGS;
  }
  this->size_ = size;
  this->count_ = 0;
  this->next_ = 0;
}

float PressureHold::add(float value) {
  this->values_[this->next_] = value;
  this->next_ = (this->next_ + 1) % this->size_;
  if (this->count_ < this->size_) {
    this->count_++;
  }

  float lowest = value;
  for (uint8_t i = 0; i < this->count_; i++) {
    if (this->values_[i] < lowest) {
      lowest = this->values_[i];
    }
  }
  return lowest;
}

float pressure_percent(float value) { return (EMPTY_VALUE - value) * 100 / EMPTY_VALUE; }

Occupancy evaluate(float side_one_value, float side_two_value) {
  Occupancy result{};
  result.side_one_percent = pressure_percent(side_one_value);
  result.side_two_percent = pressure_percent(side_two_value);
  result.side_one = result.side_one_percent > SIDE_THRESHOLD;
  result.side_two = result.side_two_percent > SIDE_THRESHOLD;
  result.someone = !result.side_one && !result.side_two && result.side_one_percent > SOMEONE_THRESHOLD &&
                   result.side_two_percent > SOMEONE_THRESHOLD;
  result.count = (result.side_one ? 1 : 0) + (result.side_two ? 1 : 0) + (result.someone ? 1 : 0);

  if (result.count == 0) {
    result.status = Status::EMPTY;
  } else if (result.count == 2) {
    result.status = Status::BOTH;
  } else if (result.side_one) {
    result.status = Status::SIDE_ONE;
  } else if (result.side_two) {
    result.status = Status::SIDE_TWO;
  } else {
    result.status = Status::SOMEONE;
  }
  return result;
}

}  // namespace esphome::bed_sensor
