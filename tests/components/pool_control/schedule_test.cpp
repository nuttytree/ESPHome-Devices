#include "pool_test.h"

namespace esphome::pool_control::testing {

static ClockTime at(uint8_t day_of_week, uint8_t hour, uint8_t minute) {
  ClockTime clock;
  clock.valid = true;
  clock.day_of_week = day_of_week;
  clock.minute_of_day = static_cast<uint16_t>(hour * 60 + minute);
  return clock;
}

TEST(Schedule, PumpWithoutSchedulesNeverDemands) {
  PumpCore pump;
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 12, 0)));
}

TEST(Schedule, StartIsInclusiveAndEndIsExclusive) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 8 * 60, 20 * 60, 60, EVERY_DAY);
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 7, 59)));
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 8, 0)));
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 19, 59)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 20, 0)));
}

TEST(Schedule, OneMinuteResolution) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 6 * 60 + 15, 6 * 60 + 45, 60, EVERY_DAY);
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 6, 14)));
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 6, 15)));
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 6, 44)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 6, 45)));
}

TEST(Schedule, WindowCanEndAtMidnight) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 22 * 60, 24 * 60, 60, EVERY_DAY);
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 23, 59)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 0, 0)));
}

TEST(Schedule, WindowFromMidnight) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 0, 60, 60, EVERY_DAY);
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 0, 0)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 1, 0)));
}

TEST(Schedule, DaysOfWeek) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 6 * 60, 18 * 60, 60, WEEKDAYS);
  pump.add_window(0, 10 * 60, 12 * 60, 60, WEEKEND);
  EXPECT_FALSE(pump.schedule_demand(at(SUNDAY, 7, 0)));
  EXPECT_TRUE(pump.schedule_demand(at(SUNDAY, 11, 0)));
  for (uint8_t day = MONDAY; day < SATURDAY; day++) {
    EXPECT_TRUE(pump.schedule_demand(at(day, 7, 0))) << "day " << int(day);
    EXPECT_TRUE(pump.schedule_demand(at(day, 11, 0))) << "day " << int(day);
  }
  EXPECT_FALSE(pump.schedule_demand(at(SATURDAY, 7, 0)));
  EXPECT_TRUE(pump.schedule_demand(at(SATURDAY, 11, 0)));
}

TEST(Schedule, MinutesPerHourRunsTheFirstMinutesOfEachHour) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 6 * 60, 18 * 60, 40, EVERY_DAY);
  for (uint8_t hour = 6; hour < 18; hour++) {
    EXPECT_TRUE(pump.schedule_demand(at(MONDAY, hour, 0))) << "hour " << int(hour);
    EXPECT_TRUE(pump.schedule_demand(at(MONDAY, hour, 39))) << "hour " << int(hour);
    EXPECT_FALSE(pump.schedule_demand(at(MONDAY, hour, 40))) << "hour " << int(hour);
    EXPECT_FALSE(pump.schedule_demand(at(MONDAY, hour, 59))) << "hour " << int(hour);
  }
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 18, 0)));
}

TEST(Schedule, MinutesRunPerDayMatchTheDutyCycle) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.add_window(0, 4 * 60, 6 * 60, 60, EVERY_DAY);
  pump.add_window(0, 6 * 60, 18 * 60, 40, EVERY_DAY);
  int minutes = 0;
  for (int minute = 0; minute < 1440; minute++)
    minutes += pump.schedule_demand(at(MONDAY, static_cast<uint8_t>(minute / 60), static_cast<uint8_t>(minute % 60)));
  EXPECT_EQ(minutes, 2 * 60 + 12 * 40);
}

TEST(Schedule, OffsetShiftsTheDutyCycle) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.set_schedule_offset(10);
  pump.add_window(0, 6 * 60, 18 * 60, 40, EVERY_DAY);
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 6, 9)));
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 6, 10)));
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 6, 49)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 6, 50)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 7, 5)));
}

TEST(Schedule, OffsetDoesNotInterruptAFullHour) {
  PumpCore pump;
  pump.set_schedule_count(1);
  pump.set_schedule_offset(15);
  pump.add_window(0, 6 * 60, 8 * 60, 60, EVERY_DAY);
  for (int minute = 6 * 60; minute < 8 * 60; minute++) {
    EXPECT_TRUE(pump.schedule_demand(at(MONDAY, static_cast<uint8_t>(minute / 60), static_cast<uint8_t>(minute % 60))))
        << "minute " << minute;
  }
}

TEST(Schedule, OnlyTheSelectedScheduleCounts) {
  PumpCore pump;
  pump.set_schedule_count(2);
  pump.add_window(0, 4 * 60, 5 * 60, 60, EVERY_DAY);
  pump.add_window(1, 4 * 60, 6 * 60, 60, EVERY_DAY);
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 4, 30)));
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 5, 30)));
  pump.set_active_schedule(1);
  EXPECT_EQ(pump.active_schedule(), 1);
  EXPECT_TRUE(pump.schedule_demand(at(MONDAY, 5, 30)));
}

TEST(Schedule, SelectingAScheduleThatDoesNotExistIsIgnored) {
  PumpCore pump;
  pump.set_schedule_count(2);
  pump.set_active_schedule(1);
  pump.set_active_schedule(2);
  EXPECT_EQ(pump.active_schedule(), 1);
}

TEST(Schedule, WindowsBeyondCapacityAreIgnored) {
  PumpCore pump;
  pump.set_schedule_count(1);
  for (int i = 0; i < POOL_CONTROL_MAX_WINDOWS; i++)
    pump.add_window(0, 0, 60, 60, EVERY_DAY);
  pump.add_window(0, 12 * 60, 13 * 60, 60, EVERY_DAY);
  EXPECT_FALSE(pump.schedule_demand(at(MONDAY, 12, 30)));
}

}  // namespace esphome::pool_control::testing
