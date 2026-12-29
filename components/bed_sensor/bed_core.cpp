#include "bed_core.h"

namespace esphome::bed_sensor {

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
