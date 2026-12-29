// Whole-controller behaviour: boot, stop-all, service mode and time.

#include <set>
#include <string>

#include "pool_test.h"

namespace esphome::pool_control::testing {

class SystemTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->main);
    this->add(this->cleaner, &this->main);
    this->add(this->heater, this->main);
    this->heater.set_target_temperature(28.0f);
    this->heater.set_temperature(25.0f);
  }

  void start_everything() {
    this->main.set_mode(PumpMode::ON);
    this->cleaner.set_mode(PumpMode::ON);
    this->heater.set_heat(true);
    this->tick();
    this->run(60);
    ASSERT_TRUE(this->main.relay());
    ASSERT_TRUE(this->cleaner.relay());
    ASSERT_TRUE(this->heater.relay());
  }

  PumpCore main;
  PumpCore cleaner;
  HeaterCore heater;
};

TEST_F(SystemTest, NothingRunsDuringTheBootDelay) {
  this->pool.set_boot_delay(30000);
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(29);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->main.status(), Status::STARTING_UP);
  EXPECT_EQ(this->cleaner.status(), Status::STARTING_UP);
  EXPECT_EQ(this->heater.status(), Status::STARTING_UP);
  this->run(1);
  EXPECT_TRUE(this->main.relay());
}

TEST_F(SystemTest, EverythingStartsInOrder) {
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  EXPECT_TRUE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  this->run(5);
  EXPECT_TRUE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  this->run(55);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(SystemTest, StopAllOpensEveryRelayAtOnce) {
  this->start_everything();
  this->pool.stop_all(this->now);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  EXPECT_FALSE(this->main.running());
  EXPECT_EQ(this->main.mode(), PumpMode::OFF);
  EXPECT_EQ(this->cleaner.mode(), PumpMode::OFF);
  EXPECT_FALSE(this->heater.heat());
}

TEST_F(SystemTest, StopAllStaysStopped) {
  this->start_everything();
  this->pool.stop_all(this->now);
  this->run(3600);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->main.status(), Status::OFF);
  EXPECT_EQ(this->heater.status(), Status::OFF);
}

TEST_F(SystemTest, StopAllSkipsCooldownAndRunOn) {
  this->start_everything();
  this->pool.stop_all(this->now);
  this->run(1);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->heater.cooling_down());
}

TEST_F(SystemTest, ServiceModeBlocksEveryStart) {
  this->pool.set_service_mode(true);
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->main.manual(true);
  this->main.run_for(600000, this->now);
  this->run(600);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->pool.service_mode());
}

TEST_F(SystemTest, LeavingServiceModeRestartsInOrder) {
  this->start_everything();
  this->pool.set_service_mode(true);
  this->run(10);
  this->pool.set_service_mode(false);
  this->run(1);
  EXPECT_TRUE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->heater.relay());
  this->run(5);
  EXPECT_TRUE(this->cleaner.relay());
  this->run(55);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(SystemTest, HeaterNeverOnWithoutARunningPump) {
  // Drive the system through a varied day and check the one invariant that matters most.
  this->main.set_has_flow_sensor(true);
  this->main.set_flow(Signal::ON);
  this->main.set_schedule_count(1);
  this->main.add_window(0, 12 * 60, 18 * 60, 40, EVERY_DAY);
  this->heater.set_heat(true);
  this->tick();
  for (int second = 0; second < 8 * 3600; second++) {
    // Flow follows the relay, except for a ten minute interruption at 14:00
    const bool interrupted = this->clock.minute_of_day >= 14 * 60 && this->clock.minute_of_day < 14 * 60 + 10;
    this->main.set_flow(this->main.relay() && !interrupted ? Signal::ON : Signal::OFF);
    if (this->clock.minute_of_day == 16 * 60)
      this->pool.set_service_mode(true);
    if (this->clock.minute_of_day == 16 * 60 + 5)
      this->pool.set_service_mode(false);
    this->run(1);
    if (this->heater.relay()) {
      ASSERT_TRUE(this->main.relay()) << "at second " << second;
      ASSERT_TRUE(this->main.running()) << "at second " << second;
    }
  }
}

TEST_F(SystemTest, PumpOutlastsTheHeaterByTheCooldownOnEveryOrderlyStop) {
  this->main.set_schedule_count(1);
  this->main.add_window(0, 12 * 60, 18 * 60, 40, EVERY_DAY);
  this->heater.set_heat(true);
  this->tick();
  int heater_stops = 0;
  uint64_t heater_stopped_at = 0;
  bool heater_was_on = false;
  bool pump_was_on = this->main.relay();
  for (int second = 0; second < 8 * 3600; second++) {
    this->run(1);
    if (heater_was_on && !this->heater.relay()) {
      heater_stops++;
      heater_stopped_at = this->now;
    }
    if (pump_was_on && !this->main.relay() && heater_stops > 0) {
      ASSERT_GE(this->now - heater_stopped_at, 600000U) << "at second " << second;
    }
    heater_was_on = this->heater.relay();
    pump_was_on = this->main.relay();
  }
  EXPECT_GE(heater_stops, 5);
}

TEST_F(PoolTest, TimeKeepsWorkingPastThe32BitRollover) {
  PumpCore pump;
  this->add(pump);
  pump.set_min_off_time(60000);
  this->now = 0xFFFFFFFFULL - 30000;  // 30 s before a 32-bit millisecond counter wraps
  pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(59);
  EXPECT_FALSE(pump.relay());
  this->run(1);
  EXPECT_TRUE(pump.relay());
  this->run(100);
  EXPECT_TRUE(pump.relay());
  EXPECT_EQ(pump.running_for(this->now), 100000U);
  EXPECT_EQ(pump.runtime_today_s(), 100U);
}

TEST_F(PoolTest, DevicesBeyondCapacityAreIgnored) {
  PumpCore pumps[POOL_CONTROL_PUMP_COUNT + 1];
  for (auto &pump : pumps)
    this->pool.add_pump(&pump);
  EXPECT_EQ(this->pool.pump_count(), static_cast<size_t>(POOL_CONTROL_PUMP_COUNT));
  HeaterCore heaters[POOL_CONTROL_HEATER_COUNT + 1];
  for (auto &heater : heaters)
    this->pool.add_heater(&heater);
  EXPECT_EQ(this->pool.heater_count(), static_cast<size_t>(POOL_CONTROL_HEATER_COUNT));
}

TEST(Strings, EveryStatusHasItsOwnText) {
  std::set<std::string> seen;
  for (int value = 0; value <= static_cast<int>(Status::FAULT_SENSOR_LOST); value++) {
    const std::string text = status_to_string(static_cast<Status>(value));
    EXPECT_NE(text, "Unknown") << "status " << value;
    EXPECT_TRUE(seen.insert(text).second) << "duplicate text: " << text;
  }
}

TEST(Strings, EveryProblemHasItsOwnText) {
  std::set<std::string> seen;
  for (int value = 0; value <= static_cast<int>(Problem::NO_TEMPERATURE); value++) {
    const std::string text = problem_to_string(static_cast<Problem>(value));
    EXPECT_NE(text, "unknown") << "problem " << value;
    EXPECT_TRUE(seen.insert(text).second) << "duplicate text: " << text;
  }
}

}  // namespace esphome::pool_control::testing
