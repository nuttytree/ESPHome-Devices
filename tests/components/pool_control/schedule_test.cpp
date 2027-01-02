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

// ── Daylight saving ──────────────────────────────────────────────────────────
//
// The schedule follows the local wall clock, so the night the clocks change is a day with
// an hour missing or an hour twice. These run that night through the whole controller,
// with a minimum off-time as a real pump has, to show the change costs no extra start.

class DaylightSavingTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->pump);
    this->pump.set_min_off_time(60000);
    this->pump.set_schedule_count(1);
  }

  /// Run for the given minutes and count how often the relay closes.
  int starts_in(uint32_t minutes) {
    int starts = 0;
    for (uint32_t i = 0; i < minutes * 60; i++) {
      const bool was_on = this->pump.relay();
      this->run(1);
      starts += this->pump.relay() && !was_on;
    }
    return starts;
  }

  PumpCore pump;
};

TEST_F(DaylightSavingTest, SpringForwardInsideAWindowDoesNotInterruptThePump) {
  this->pump.add_window(0, 1 * 60, 4 * 60, 60, EVERY_DAY);
  // Early enough that the minimum off-time after power-up is over when the window opens
  this->set_time(SUNDAY, 0, 58);
  this->tick();
  EXPECT_EQ(this->starts_in(61), 1);
  this->run(59);
  // 01:59:59 is followed by 03:00:00
  this->set_time(SUNDAY, 3, 0);
  EXPECT_EQ(this->starts_in(59), 0);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_SCHEDULE);
  EXPECT_EQ(this->starts_in(2), 0);
  EXPECT_FALSE(this->pump.relay());
  // Three hours on the clock were two hours of running
  EXPECT_NEAR(this->pump.runtime_today_s(), 2 * 3600, 5);
}

TEST_F(DaylightSavingTest, AWindowInTheMissingHourDoesNotRunThatNight) {
  this->pump.add_window(0, 2 * 60, 3 * 60, 60, EVERY_DAY);
  this->set_time(SUNDAY, 1, 30);
  this->tick();
  EXPECT_EQ(this->starts_in(29), 0);
  this->run(59);
  this->set_time(SUNDAY, 3, 0);
  EXPECT_EQ(this->starts_in(120), 0);
  EXPECT_EQ(this->pump.status(), Status::IDLE);
  EXPECT_EQ(this->pump.runtime_today_s(), 0u);
}

TEST_F(DaylightSavingTest, SpringForwardIntoAWindowStartsThePumpOnce) {
  this->pump.add_window(0, 3 * 60, 4 * 60, 60, EVERY_DAY);
  this->set_time(SUNDAY, 1, 30);
  this->tick();
  EXPECT_EQ(this->starts_in(29), 0);
  this->run(59);
  this->set_time(SUNDAY, 3, 0);
  EXPECT_EQ(this->starts_in(59), 1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->starts_in(2), 0);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(DaylightSavingTest, FallBackRunsAWindowInTheRepeatedHourTwiceWithoutARestart) {
  this->pump.add_window(0, 1 * 60, 2 * 60, 60, EVERY_DAY);
  this->set_time(SUNDAY, 0, 59);
  this->tick();
  EXPECT_EQ(this->starts_in(60), 1);
  this->run(59);
  // 01:59:59 is followed by 01:00:00
  this->set_time(SUNDAY, 1, 0);
  EXPECT_EQ(this->starts_in(59), 0);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->starts_in(2), 0);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_NEAR(this->pump.runtime_today_s(), 2 * 3600, 5);
}

TEST_F(DaylightSavingTest, FallBackAfterAWindowRunsItAgain) {
  // 01:00 to 01:30 has ended when the clock goes back to 01:00, so it comes round again
  this->pump.add_window(0, 1 * 60, 1 * 60 + 30, 60, EVERY_DAY);
  this->set_time(SUNDAY, 0, 59);
  this->tick();
  EXPECT_EQ(this->starts_in(60), 1);
  EXPECT_FALSE(this->pump.relay());
  this->run(59);
  this->set_time(SUNDAY, 1, 0);
  EXPECT_EQ(this->starts_in(60), 1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_NEAR(this->pump.runtime_today_s(), 3600, 5);
}

TEST_F(DaylightSavingTest, AManualStartSurvivesSpringForwardWhenTheScheduleDoesNotChange) {
  this->pump.add_window(0, 2 * 60, 3 * 60, 60, EVERY_DAY);
  this->set_time(SUNDAY, 1, 30);
  this->tick();
  this->pump.manual(true);
  EXPECT_EQ(this->starts_in(29), 1);
  this->run(59);
  // The window that would have ended the override never happens: off before, off after
  this->set_time(SUNDAY, 3, 0);
  EXPECT_EQ(this->starts_in(30), 0);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
}

}  // namespace esphome::pool_control::testing
