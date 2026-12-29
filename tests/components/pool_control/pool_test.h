#pragma once

#include <gtest/gtest.h>

#include "pool_core.h"

namespace esphome::pool_control::testing {

static constexpr uint8_t SUNDAY = 1;
static constexpr uint8_t MONDAY = 2;
static constexpr uint8_t SATURDAY = 7;
static constexpr uint8_t WEEKDAYS = 0b0111110;
static constexpr uint8_t WEEKEND = 0b1000001;

/// A pool that is ticked once a second, with a wall clock that advances alongside.
///
/// Boot delay and minimum off-time default to zero here so that a test only has to wait for
/// the timer it is about. The tests of those two timers set them explicitly.
class PoolTest : public ::testing::Test {
 protected:
  void SetUp() override {
    this->pool.set_boot_delay(0);
    this->set_time(MONDAY, 12, 0);
  }

  /// A pump with no minimum off-time, added to the pool.
  void add(PumpCore &pump, PumpCore *upstream = nullptr) {
    pump.set_min_off_time(0);
    pump.set_upstream(upstream);
    this->pool.add_pump(&pump);
  }

  /// A heater with no minimum on- or off-time, added to the pool.
  void add(HeaterCore &heater, PumpCore &upstream) {
    heater.set_min_on_time(0);
    heater.set_min_off_time(0);
    heater.set_upstream(&upstream);
    this->pool.add_heater(&heater);
  }

  void set_time(uint8_t day_of_week, uint8_t hour, uint8_t minute) {
    this->clock.valid = true;
    this->clock.day_of_week = day_of_week;
    this->clock.minute_of_day = static_cast<uint16_t>(hour * 60 + minute);
    this->second_ = 0;
  }

  void tick() { this->pool.tick(this->now, this->clock); }

  /// Advance by whole seconds, ticking after each one.
  void run(uint32_t seconds) {
    for (uint32_t i = 0; i < seconds; i++) {
      this->now += 1000;
      if (++this->second_ == 60) {
        this->second_ = 0;
        if (++this->clock.minute_of_day == 1440) {
          this->clock.minute_of_day = 0;
          this->clock.day_of_week = static_cast<uint8_t>(this->clock.day_of_week % 7 + 1);
          this->clock.day_of_year++;
        }
      }
      this->tick();
    }
  }

  void run_minutes(uint32_t minutes) { this->run(minutes * 60); }

  PoolCore pool;
  ClockTime clock;
  uint64_t now{5000};
  uint8_t second_{0};
};

}  // namespace esphome::pool_control::testing
