#include "pool_test.h"

namespace esphome::pool_control::testing {

class PumpTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->pump);
  }

  /// Give the pump one schedule that runs it every day from 13:00 to 14:00.
  void schedule_one_to_two() {
    this->pump.set_schedule_count(1);
    this->pump.add_window(0, 13 * 60, 14 * 60, 60, EVERY_DAY);
  }

  PumpCore pump;
};

// ── Modes ────────────────────────────────────────────────────────────────────

TEST_F(PumpTest, AutoWithNothingToDoIsIdle) {
  this->tick();
  EXPECT_FALSE(this->pump.relay());
  EXPECT_FALSE(this->pump.running());
  EXPECT_EQ(this->pump.status(), Status::IDLE);
}

TEST_F(PumpTest, ModeOnRuns) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_TRUE(this->pump.relay());
  EXPECT_TRUE(this->pump.running());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
}

TEST_F(PumpTest, ModeOffStops) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_FALSE(this->pump.running());
  EXPECT_EQ(this->pump.status(), Status::OFF);
}

TEST_F(PumpTest, ModeOffOverridesTheSchedule) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 30);
  this->pump.set_mode(PumpMode::OFF);
  this->run(10);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::OFF);
}

// ── Schedule ─────────────────────────────────────────────────────────────────

TEST_F(PumpTest, AutoFollowsTheSchedule) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 12, 59);
  this->tick();
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::IDLE);

  this->run(60);  // 13:00
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_SCHEDULE);

  this->run_minutes(59);
  EXPECT_TRUE(this->pump.relay());
  this->run_minutes(1);  // 14:00
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::IDLE);
}

TEST_F(PumpTest, DutyCycleSwitchesOnlyTwiceAnHour) {
  this->pump.set_schedule_count(1);
  this->pump.add_window(0, 6 * 60, 18 * 60, 40, EVERY_DAY);
  this->set_time(MONDAY, 6, 0);
  this->tick();
  int changes = 0;
  bool last = this->pump.relay();
  EXPECT_TRUE(last);
  for (int second = 0; second < 3600; second++) {
    this->run(1);
    if (this->pump.relay() != last) {
      changes++;
      last = this->pump.relay();
    }
  }
  EXPECT_EQ(changes, 2);  // off at 6:40, on again at 7:00
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, WithoutAClockTheScheduleDoesNothing) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 30);
  this->clock.valid = false;
  this->run(10);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::CLOCK_NOT_SET);
}

TEST_F(PumpTest, WithoutAClockModeOnStillRuns) {
  this->schedule_one_to_two();
  this->clock.valid = false;
  this->pump.set_mode(PumpMode::ON);
  this->run(2);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, ClockArrivingStartsTheSchedule) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 30);
  this->clock.valid = false;
  this->run(10);
  this->clock.valid = true;
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, AClockJumpCausesOneTransition) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 30);
  this->tick();
  EXPECT_TRUE(this->pump.relay());
  this->set_time(MONDAY, 15, 0);  // the clock is corrected forwards
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  this->run(120);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, ChangingTheScheduleTakesEffect) {
  this->pump.set_schedule_count(2);
  this->pump.add_window(0, 4 * 60, 5 * 60, 60, EVERY_DAY);
  this->pump.add_window(1, 12 * 60, 13 * 60, 60, EVERY_DAY);
  this->tick();
  EXPECT_FALSE(this->pump.relay());
  this->pump.set_active_schedule(1);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

// ── Manual override ──────────────────────────────────────────────────────────

TEST_F(PumpTest, SwitchOnRunsUntilTheNextScheduleTransition) {
  this->schedule_one_to_two();
  this->tick();  // 12:00, idle
  this->pump.manual(true);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);

  this->run_minutes(60);  // 13:00, the schedule takes over
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_SCHEDULE);

  this->run_minutes(60);  // 14:00, and ends the run
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, SwitchOffStaysOffUntilTheNextScheduleTransition) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 30);
  this->tick();
  EXPECT_TRUE(this->pump.relay());

  this->pump.manual(false);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::MANUAL_OFF);

  this->run_minutes(29);
  EXPECT_EQ(this->pump.status(), Status::MANUAL_OFF);
  this->run_minutes(1);  // 14:00, the schedule would have stopped it anyway
  EXPECT_EQ(this->pump.status(), Status::IDLE);

  this->run_minutes(23 * 60);  // 13:00 the next day
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, SwitchOnWithoutAScheduleStaysOn) {
  this->tick();
  this->pump.manual(true);
  this->run_minutes(48 * 60);
  EXPECT_TRUE(this->pump.relay());
  this->pump.manual(false);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, SwitchCannotStartAPumpWhoseModeIsOff) {
  this->pump.set_mode(PumpMode::OFF);
  this->tick();
  this->pump.manual(true);
  this->run(5);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::OFF);
  // ...and the ignored command does not come back to life later
  this->pump.set_mode(PumpMode::AUTO);
  this->run(5);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, SwitchOffInModeOnStopsThePump) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pump.manual(false);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::MANUAL_OFF);
  this->pump.manual(true);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, ChangingTheModeDropsTheOverride) {
  this->tick();
  this->pump.manual(true);
  this->run(1);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  this->pump.set_mode(PumpMode::AUTO);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

// ── Timed run ────────────────────────────────────────────────────────────────

TEST_F(PumpTest, TimedRunRunsForItsDuration) {
  this->tick();
  this->pump.run_for(600000, this->now);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_TIMED);
  // The relay turned on a second after the command, and the time counts from there
  this->run(599);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::IDLE);
}

TEST_F(PumpTest, TimedRunCountsFromTheRelayAfterTheMinimumOffTime) {
  this->pump.set_min_off_time(30000);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(40);
  this->pump.set_mode(PumpMode::AUTO);
  this->run(1);
  ASSERT_FALSE(this->pump.relay());
  this->pump.run_for(60000, this->now);
  this->run(29);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::MINIMUM_OFF_TIME);
  this->run(1);
  ASSERT_TRUE(this->pump.relay());
  this->run(59);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_TIMED);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, TimedRunOnARunningPumpCountsFromTheCommand) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 59);
  this->tick();
  this->run(30);
  ASSERT_TRUE(this->pump.relay());
  this->pump.run_for(120000, this->now);
  // The schedule ends 30 s after the command; the timed run carries on to 120 s
  this->run(119);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_TIMED);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, ASecondTimedRunStartsTheTimeAgain) {
  this->tick();
  this->pump.run_for(60000, this->now);
  this->run(31);
  this->pump.run_for(60000, this->now);
  this->run(59);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, TimedRunKeepsCountingThroughAnInterlock) {
  this->tick();
  this->pump.run_for(60000, this->now);
  this->run(1);
  ASSERT_TRUE(this->pump.relay());
  this->pump.set_interlock(true);
  this->run(20);
  EXPECT_FALSE(this->pump.relay());
  this->pump.set_interlock(false);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  // 21 s of the 60 s went by while the pump was held off
  this->run(38);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, TimedRunIsIgnoredInModeOff) {
  this->pump.set_mode(PumpMode::OFF);
  this->tick();
  this->pump.run_for(600000, this->now);
  this->run(5);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, TimedRunReplacesASwitchOff) {
  this->schedule_one_to_two();
  this->set_time(MONDAY, 13, 30);
  this->tick();
  this->pump.manual(false);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  this->pump.run_for(60000, this->now);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, SwitchOffCancelsATimedRun) {
  this->tick();
  this->pump.run_for(600000, this->now);
  this->run(5);
  this->pump.manual(false);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

// ── Cycle limits ─────────────────────────────────────────────────────────────

TEST_F(PumpTest, BootDelayHoldsThePumpOff) {
  this->pool.set_boot_delay(30000);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::STARTING_UP);
  EXPECT_TRUE(this->pool.booting());
  this->run(29);
  EXPECT_FALSE(this->pump.relay());
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->pool.booting());
}

TEST_F(PumpTest, MinimumOffTimeCountsFromBoot) {
  this->pump.set_min_off_time(60000);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::MINIMUM_OFF_TIME);
  this->run(59);
  EXPECT_FALSE(this->pump.relay());
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, MinimumOffTimeBetweenRuns) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pump.set_min_off_time(60000);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  this->pump.set_mode(PumpMode::ON);
  this->run(59);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::MINIMUM_OFF_TIME);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, MinimumOnTimeOutlastsTheDemand) {
  this->pump.set_min_on_time(120000);
  this->tick();
  this->pump.run_for(10000, this->now);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  this->run(30);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MINIMUM_ON_TIME);
  this->run(89);  // on for 119 s
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, ModeOffIgnoresTheMinimumOnTime) {
  this->pump.set_min_on_time(120000);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

// ── Interlocks ───────────────────────────────────────────────────────────────

TEST_F(PumpTest, ServiceModeStopsAndBlocks) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pool.set_service_mode(true);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::SERVICE_MODE);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  this->pool.set_service_mode(false);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(PumpTest, ServiceModeIgnoresTheMinimumOnTime) {
  this->pump.set_min_on_time(120000);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pool.set_service_mode(true);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(PumpTest, InterlockStopsAndBlocks) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->pump.set_interlock(true);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::INTERLOCK);
  this->pump.set_interlock(false);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

// ── Statistics ───────────────────────────────────────────────────────────────

TEST_F(PumpTest, RuntimeCountsRunningTime) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(3600);
  EXPECT_EQ(this->pump.runtime_today_s(), 3600U);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);  // the relay opens on this tick, one second later
  EXPECT_EQ(this->pump.runtime_today_s(), 3601U);
  this->run(600);
  EXPECT_EQ(this->pump.runtime_today_s(), 3601U);
}

TEST_F(PumpTest, RuntimeResetsAtMidnight) {
  this->set_time(MONDAY, 23, 0);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run_minutes(59);
  EXPECT_EQ(this->pump.runtime_today_s(), 59U * 60U);
  this->run_minutes(11);  // 00:10
  EXPECT_EQ(this->pump.runtime_today_s(), 10U * 60U);
}

TEST_F(PumpTest, RuntimeCountsWithoutAClock) {
  this->clock.valid = false;
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(100);
  EXPECT_EQ(this->pump.runtime_today_s(), 100U);
}

TEST_F(PumpTest, RunningForMeasuresTheCurrentRun) {
  EXPECT_EQ(this->pump.running_for(this->now), 0U);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(42);
  EXPECT_EQ(this->pump.running_for(this->now), 42000U);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_EQ(this->pump.running_for(this->now), 0U);
}

}  // namespace esphome::pool_control::testing
