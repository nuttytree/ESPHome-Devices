// Pumps that require another pump: lead time, run-on time and the order things stop in.

#include "pool_test.h"

namespace esphome::pool_control::testing {

class DependencyTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->main);
    this->add(this->cleaner, &this->main);
  }

  /// Both pumps on and settled.
  void start_both() {
    this->main.set_mode(PumpMode::ON);
    this->cleaner.set_mode(PumpMode::ON);
    this->tick();
    this->run(10);
    ASSERT_TRUE(this->main.relay());
    ASSERT_TRUE(this->cleaner.relay());
  }

  PumpCore main;
  PumpCore cleaner;
};

// ── Starting ─────────────────────────────────────────────────────────────────

TEST_F(DependencyTest, DownstreamWaitsForTheLeadTime) {
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_TRUE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_EQ(this->cleaner.status(), Status::WAITING_FOR_PUMP);
  this->run(4);
  EXPECT_FALSE(this->cleaner.relay());
  this->run(1);
  EXPECT_TRUE(this->cleaner.relay());
  EXPECT_EQ(this->cleaner.status(), Status::RUNNING_MANUAL);
}

TEST_F(DependencyTest, TimedRunCountsFromTheRelayNotFromTheCommand) {
  this->cleaner.set_lead_time(20000);
  this->tick();
  this->cleaner.run_for(60000, this->now);
  this->run(1);
  ASSERT_TRUE(this->main.relay());
  this->run(19);
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_EQ(this->cleaner.status(), Status::WAITING_FOR_PUMP);
  this->run(1);
  ASSERT_TRUE(this->cleaner.relay());
  EXPECT_EQ(this->cleaner.status(), Status::RUNNING_TIMED);
  this->run(59);
  EXPECT_TRUE(this->cleaner.relay());
  this->run(1);
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, ATimedRunThatCannotStartWithinItsDurationIsDropped) {
  this->main.set_mode(PumpMode::OFF);
  this->tick();
  this->cleaner.run_for(60000, this->now);
  this->run(59);
  EXPECT_EQ(this->cleaner.status(), Status::WAITING_FOR_PUMP);
  this->run(1);
  EXPECT_EQ(this->cleaner.status(), Status::IDLE);
  // The upstream pump coming back later does not start the cleaner by surprise
  this->main.set_mode(PumpMode::AUTO);
  this->run(30);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, ATimedRunThatStartsLateStillRunsInFull) {
  this->main.set_mode(PumpMode::OFF);
  this->tick();
  this->cleaner.run_for(60000, this->now);
  this->run(40);
  this->main.set_mode(PumpMode::AUTO);
  this->run(6);
  ASSERT_TRUE(this->cleaner.relay());
  this->run(59);
  EXPECT_TRUE(this->cleaner.relay());
  this->run(1);
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, LeadTimeIsConfigurable) {
  this->cleaner.set_lead_time(20000);
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->run(19);
  EXPECT_FALSE(this->cleaner.relay());
  this->run(1);
  EXPECT_TRUE(this->cleaner.relay());
}

TEST_F(DependencyTest, LeadTimeCountsFromProvenRunningNotFromTheRelay) {
  this->main.set_has_flow_sensor(true);
  this->main.set_flow(Signal::OFF);
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->run(20);  // relay on for 20 s, still priming
  EXPECT_FALSE(this->cleaner.relay());
  this->main.set_flow(Signal::ON);
  this->run(5);
  EXPECT_FALSE(this->cleaner.relay());
  this->run(1);
  EXPECT_TRUE(this->cleaner.relay());
}

TEST_F(DependencyTest, DownstreamDemandStartsTheUpstreamPump) {
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_TRUE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::RUNNING_DOWNSTREAM);
  this->run(5);
  EXPECT_TRUE(this->cleaner.relay());
}

TEST_F(DependencyTest, DownstreamScheduleStartsAndStopsTheUpstreamPump) {
  this->cleaner.set_schedule_count(1);
  this->cleaner.add_window(0, 13 * 60, 14 * 60, 60, EVERY_DAY);
  this->set_time(MONDAY, 12, 59);
  this->tick();
  EXPECT_FALSE(this->main.relay());

  this->run(60);  // 13:00
  EXPECT_TRUE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  this->run(5);
  EXPECT_TRUE(this->cleaner.relay());
  EXPECT_EQ(this->cleaner.status(), Status::RUNNING_SCHEDULE);

  this->run(3600 - 5);  // 14:00
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_TRUE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::RUNNING_RUN_ON);
  this->run(5);
  EXPECT_FALSE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::IDLE);
}

TEST_F(DependencyTest, UpstreamModeOffBlocksTheDownstreamPump) {
  this->main.set_mode(PumpMode::OFF);
  this->cleaner.set_mode(PumpMode::ON);
  this->run(60);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_EQ(this->main.status(), Status::OFF);
  EXPECT_EQ(this->cleaner.status(), Status::WAITING_FOR_PUMP);
}

TEST_F(DependencyTest, ADownstreamPumpThatIsOffDoesNotStartTheUpstreamPump) {
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->cleaner.manual(false);
  this->run(60);
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_FALSE(this->main.relay());
}

TEST_F(DependencyTest, ADownstreamPumpInFaultDoesNotStartTheUpstreamPump) {
  this->cleaner.restore_fault(Problem::NO_FLOW);
  this->cleaner.set_mode(PumpMode::ON);
  this->run(60);
  EXPECT_FALSE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::IDLE);
}

TEST_F(DependencyTest, ADownstreamPumpUnderInterlockDoesNotStartTheUpstreamPump) {
  this->cleaner.set_interlock(true);
  this->cleaner.set_mode(PumpMode::ON);
  this->run(60);
  EXPECT_FALSE(this->main.relay());
}

// ── Stopping ─────────────────────────────────────────────────────────────────

TEST_F(DependencyTest, UpstreamRunsOnAfterTheDownstreamPumpStops) {
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  this->cleaner.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_TRUE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::RUNNING_RUN_ON);
  this->run(4);
  EXPECT_TRUE(this->main.relay());
  this->run(1);
  EXPECT_FALSE(this->main.relay());
}

TEST_F(DependencyTest, RunOnTimeIsConfigurable) {
  this->cleaner.set_run_on_time(30000);
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  this->cleaner.set_mode(PumpMode::OFF);
  this->run(1);
  this->run(29);
  EXPECT_TRUE(this->main.relay());
  this->run(1);
  EXPECT_FALSE(this->main.relay());
}

TEST_F(DependencyTest, UpstreamWithItsOwnDemandKeepsRunning) {
  this->start_both();
  this->cleaner.set_mode(PumpMode::OFF);
  this->run(60);
  EXPECT_TRUE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::RUNNING_MANUAL);
}

TEST_F(DependencyTest, TurningTheUpstreamPumpOffStopsTheDownstreamPumpFirst) {
  this->start_both();
  this->main.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_TRUE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::RUNNING_RUN_ON);
  EXPECT_EQ(this->cleaner.status(), Status::WAITING_FOR_PUMP);
  this->run(4);
  EXPECT_TRUE(this->main.relay());
  this->run(1);
  EXPECT_FALSE(this->main.relay());
  EXPECT_EQ(this->main.status(), Status::OFF);
}

TEST_F(DependencyTest, UpstreamScheduleEndingStopsTheDownstreamPumpFirst) {
  // The cleaner asks for the main pump too, so the main pump's own schedule ending changes
  // nothing while the cleaner still wants to run.
  this->main.set_schedule_count(1);
  this->main.add_window(0, 12 * 60, 13 * 60, 60, EVERY_DAY);
  this->cleaner.set_schedule_count(1);
  this->cleaner.add_window(0, 12 * 60, 13 * 60 + 30, 60, EVERY_DAY);
  this->tick();
  this->run(3600 + 60);  // 13:01
  EXPECT_TRUE(this->main.relay());
  EXPECT_TRUE(this->cleaner.relay());
  EXPECT_EQ(this->main.status(), Status::RUNNING_DOWNSTREAM);
  this->run(30 * 60);  // 13:31
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, MinimumOnTimeDoesNotKeepADownstreamPumpOnWhenUpstreamStops) {
  this->cleaner.set_min_on_time(600000);
  this->start_both();
  this->main.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->cleaner.relay());
}

// ── Upstream trouble ─────────────────────────────────────────────────────────

TEST_F(DependencyTest, DownstreamStopsWhenTheUpstreamPumpIsNoLongerRunning) {
  this->main.set_has_flow_sensor(true);
  this->main.set_flow(Signal::ON);
  this->start_both();

  this->main.set_flow(Signal::OFF);
  this->run(5);
  EXPECT_TRUE(this->cleaner.relay());
  this->run(1);
  // Warn action: the main relay stays on, but the pump is not running, so the cleaner stops.
  EXPECT_TRUE(this->main.relay());
  EXPECT_FALSE(this->main.running());
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_EQ(this->cleaner.status(), Status::WAITING_FOR_PUMP);
}

TEST_F(DependencyTest, DownstreamResumesAfterTheLeadTimeWhenUpstreamRunsAgain) {
  this->main.set_has_flow_sensor(true);
  this->main.set_flow(Signal::ON);
  this->start_both();
  this->main.set_flow(Signal::OFF);
  this->run(60);
  EXPECT_FALSE(this->cleaner.relay());

  this->main.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->main.running());
  this->run(4);
  EXPECT_FALSE(this->cleaner.relay());
  this->run(1);
  EXPECT_TRUE(this->cleaner.relay());
}

TEST_F(DependencyTest, DownstreamStopsInTheSameTickAsAnUpstreamFault) {
  this->main.set_has_flow_sensor(true);
  this->main.set_flow(Signal::ON);
  this->main.set_not_running_action(NotRunningAction::FAULT);
  this->start_both();
  this->main.set_flow(Signal::OFF);
  this->run(5);
  EXPECT_TRUE(this->main.relay());
  EXPECT_TRUE(this->cleaner.relay());
  this->run(1);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, ADownstreamFaultLeavesTheUpstreamPumpRunning) {
  this->cleaner.set_has_flow_sensor(true);
  this->cleaner.set_flow(Signal::OFF);
  this->cleaner.set_not_running_action(NotRunningAction::FAULT);
  this->cleaner.set_max_retries(0);
  this->main.set_mode(PumpMode::ON);
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->run(120);
  EXPECT_EQ(this->cleaner.fault_state(), FaultState::LATCHED);
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_TRUE(this->main.relay());
  EXPECT_FALSE(this->main.has_problem());
}

TEST_F(DependencyTest, ServiceModeStopsEverythingAtOnce) {
  this->start_both();
  this->pool.set_service_mode(true);
  this->run(1);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, AnUpstreamInterlockStopsEverythingAtOnce) {
  this->start_both();
  this->main.set_interlock(true);
  this->run(1);
  EXPECT_FALSE(this->main.relay());
  EXPECT_FALSE(this->cleaner.relay());
}

TEST_F(DependencyTest, ADownstreamInterlockStillGetsItsRunOn) {
  this->cleaner.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  this->cleaner.set_interlock(true);
  this->run(1);
  EXPECT_FALSE(this->cleaner.relay());
  EXPECT_TRUE(this->main.relay());
  this->run(5);
  EXPECT_FALSE(this->main.relay());
}

// ── Other shapes ─────────────────────────────────────────────────────────────

TEST_F(PoolTest, ThreeLevelsStartAndStopInOrder) {
  PumpCore first;
  PumpCore second;
  PumpCore third;
  this->add(first);
  this->add(second, &first);
  this->add(third, &second);

  third.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_TRUE(first.relay());
  EXPECT_FALSE(second.relay());
  this->run(5);
  EXPECT_TRUE(second.relay());
  EXPECT_FALSE(third.relay());
  this->run(5);
  EXPECT_TRUE(third.relay());

  third.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(third.relay());
  EXPECT_TRUE(second.relay());
  EXPECT_TRUE(first.relay());
  this->run(5);
  EXPECT_FALSE(second.relay());
  EXPECT_TRUE(first.relay());
  this->run(5);
  EXPECT_FALSE(first.relay());
}

TEST_F(PoolTest, ThreeLevelsUnwindWhenTheFirstIsTurnedOff) {
  PumpCore first;
  PumpCore second;
  PumpCore third;
  this->add(first);
  this->add(second, &first);
  this->add(third, &second);
  first.set_mode(PumpMode::ON);
  second.set_mode(PumpMode::ON);
  third.set_mode(PumpMode::ON);
  this->tick();
  this->run(20);
  ASSERT_TRUE(third.relay());

  first.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(third.relay());
  EXPECT_TRUE(second.relay());
  EXPECT_TRUE(first.relay());
  this->run(5);
  EXPECT_FALSE(second.relay());
  EXPECT_TRUE(first.relay());
  this->run(5);
  EXPECT_FALSE(first.relay());
}

TEST_F(PoolTest, TwoDownstreamPumpsShareOneUpstreamPump) {
  PumpCore main;
  PumpCore cleaner;
  PumpCore waterfall;
  this->add(main);
  this->add(cleaner, &main);
  this->add(waterfall, &main);
  cleaner.set_mode(PumpMode::ON);
  waterfall.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  ASSERT_TRUE(cleaner.relay());
  ASSERT_TRUE(waterfall.relay());

  cleaner.set_mode(PumpMode::OFF);
  this->run(60);
  EXPECT_TRUE(main.relay());  // the waterfall still needs it
  waterfall.set_mode(PumpMode::OFF);
  this->run(6);
  EXPECT_FALSE(main.relay());
}

TEST_F(PoolTest, IndependentPumpsDoNotAffectEachOther) {
  PumpCore pool_pump;
  PumpCore fountain;
  this->add(pool_pump);
  this->add(fountain);
  fountain.set_has_flow_sensor(true);
  fountain.set_not_running_action(NotRunningAction::FAULT);
  fountain.set_max_retries(0);
  pool_pump.set_mode(PumpMode::ON);
  fountain.set_mode(PumpMode::ON);
  this->tick();
  EXPECT_TRUE(pool_pump.relay());
  EXPECT_TRUE(fountain.relay());  // no lead time between unrelated pumps
  this->run(60);
  EXPECT_EQ(fountain.fault_state(), FaultState::LATCHED);
  EXPECT_TRUE(pool_pump.relay());
  EXPECT_TRUE(pool_pump.running());
}

TEST_F(PoolTest, APoolWithNoDevicesTicks) {
  this->run(10);
  EXPECT_EQ(this->pool.pump_count(), 0U);
  EXPECT_EQ(this->pool.heater_count(), 0U);
}

}  // namespace esphome::pool_control::testing
