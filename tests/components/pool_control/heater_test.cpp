#include <cmath>

#include "pool_test.h"

namespace esphome::pool_control::testing {

// Target 28 °C with the default deadband and overrun of 0.2778 °C: heat on at or below
// 27.7222, off at or above 28.2778.
static constexpr float COLD = 25.0f;
static constexpr float TARGET = 28.0f;

class HeaterTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->pump);
    this->add(this->heater, this->pump);
    this->heater.set_target_temperature(TARGET);
    this->heater.set_temperature(COLD);
  }

  /// Pump on by its mode, heater in heat mode and firing.
  void start_heating() {
    this->pump.set_mode(PumpMode::ON);
    this->heater.set_heat(true);
    this->tick();
    this->run(60);
    ASSERT_TRUE(this->heater.relay());
  }

  PumpCore pump;
  HeaterCore heater;
};

// ── The pump interlock ───────────────────────────────────────────────────────

TEST_F(HeaterTest, DoesNotHeatWithThePumpOff) {
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::WAITING_FOR_PUMP);
}

TEST_F(HeaterTest, DoesNotStartThePumpByDefault) {
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::IDLE);
}

TEST_F(HeaterTest, HeatsOnceThePumpHasRunForTheSettleTime) {
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::WAITING_FOR_TEMPERATURE);
  this->run(59);
  EXPECT_FALSE(this->heater.relay());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterTest, SettleTimeIsConfigurable) {
  this->heater.set_settle_time(180000);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(179);
  EXPECT_FALSE(this->heater.relay());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, SettleTimeCountsFromProvenRunning) {
  this->pump.set_has_flow_sensor(true);
  this->pump.set_flow(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(25);  // priming
  this->pump.set_flow(Signal::ON);
  this->run(60);
  EXPECT_FALSE(this->heater.relay());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, StopsInTheSameTickThePumpStopsRunning) {
  this->pump.set_has_flow_sensor(true);
  this->pump.set_flow(Signal::ON);
  this->start_heating();
  this->pump.set_flow(Signal::OFF);
  this->run(5);
  EXPECT_TRUE(this->heater.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.running());
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, ResumesAfterTheSettleTimeWhenFlowReturns) {
  // The disconnect switch is turned off to add chlorine, then back on.
  this->pump.set_has_flow_sensor(true);
  this->pump.set_flow(Signal::ON);
  this->start_heating();
  this->pump.set_flow(Signal::OFF);
  this->run(120);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->heater.relay());

  this->pump.set_flow(Signal::ON);
  this->run(1);
  this->run(59);
  EXPECT_FALSE(this->heater.relay());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, StopsInTheSameTickAsAPumpFault) {
  this->pump.set_has_flow_sensor(true);
  this->pump.set_flow(Signal::ON);
  this->pump.set_not_running_action(NotRunningAction::FAULT);
  this->start_heating();
  this->pump.set_flow(Signal::OFF);
  this->run(6);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, DoesNotFireWhileThePumpIsOnlyFinishingItsMinimumOnTime) {
  this->pump.set_min_on_time(600000);
  this->heater.set_heat(true);
  this->tick();
  this->pump.run_for(20000, this->now);
  this->run(120);
  ASSERT_TRUE(this->pump.relay());
  ASSERT_EQ(this->pump.status(), Status::RUNNING_MINIMUM_ON_TIME);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::WAITING_FOR_PUMP);
}

// ── The thermostat ───────────────────────────────────────────────────────────

TEST_F(HeaterTest, HeatModeOffNeverHeats) {
  this->pump.set_mode(PumpMode::ON);
  this->run(600);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::OFF);
}

TEST_F(HeaterTest, StopsAtTargetPlusOverrun) {
  this->start_heating();
  this->heater.set_temperature(28.2f);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  this->heater.set_temperature(28.3f);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, StartsAgainAtTargetMinusDeadband) {
  this->start_heating();
  this->heater.set_temperature(28.3f);
  this->run(1);
  ASSERT_FALSE(this->heater.relay());
  this->heater.set_temperature(27.8f);
  this->run(10);
  EXPECT_FALSE(this->heater.relay());
  this->heater.set_temperature(27.7f);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, DoesNotStartInsideTheDeadband) {
  this->heater.set_temperature(27.9f);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::IDLE);
}

TEST_F(HeaterTest, DeadbandAndOverrunAreConfigurable) {
  this->heater.set_heat_deadband(1.0f);
  this->heater.set_heat_overrun(0.0f);
  this->heater.set_temperature(27.5f);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->run(120);
  EXPECT_FALSE(this->heater.relay());
  this->heater.set_temperature(27.0f);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  this->heater.set_temperature(28.0f);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, RaisingTheTargetStartsHeating) {
  this->heater.set_target_temperature(20.0f);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->run(120);
  ASSERT_FALSE(this->heater.relay());
  this->heater.set_target_temperature(30.0f);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, SwitchingHeatOffStopsAtOnce) {
  this->heater.set_min_on_time(180000);
  this->start_heating();
  this->heater.set_heat(false);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, MinimumOnTimeOutlastsReachingTheTarget) {
  this->heater.set_min_on_time(180000);
  this->start_heating();
  this->heater.set_temperature(30.0f);
  this->run(178);
  EXPECT_TRUE(this->heater.relay());
  this->run(2);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, MinimumOffTimeDelaysFiringAgain) {
  this->start_heating();
  this->heater.set_min_off_time(180000);
  this->heater.set_temperature(30.0f);
  this->run(1);
  ASSERT_FALSE(this->heater.relay());
  this->heater.set_temperature(COLD);
  this->run(179);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::MINIMUM_OFF_TIME);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, MinimumOffTimeCountsFromBoot) {
  this->heater.set_min_off_time(180000);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(179);
  EXPECT_FALSE(this->heater.relay());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

// ── The temperature reading ──────────────────────────────────────────────────

TEST_F(HeaterTest, TemperatureIsUnknownUntilThePumpHasSettled) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(59);
  EXPECT_TRUE(std::isnan(this->heater.current_temperature()));
  this->run(1);
  EXPECT_FLOAT_EQ(this->heater.current_temperature(), COLD);
}

TEST_F(HeaterTest, TemperatureTracksWhileThePumpRuns) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(60);
  this->heater.set_temperature(26.5f);
  this->run(1);
  EXPECT_FLOAT_EQ(this->heater.current_temperature(), 26.5f);
}

TEST_F(HeaterTest, TemperatureIsHeldWhileThePumpIsOff) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(60);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  this->heater.set_temperature(40.0f);  // stagnant water in a hot pipe
  this->run(600);
  EXPECT_FLOAT_EQ(this->heater.current_temperature(), COLD);
}

TEST_F(HeaterTest, AStagnantReadingDoesNotStartOrStopHeatLater) {
  // Hot stagnant water must not count as "at temperature" once the pump runs again.
  this->heater.set_temperature(40.0f);
  this->heater.set_heat(true);
  this->run(600);
  this->pump.set_mode(PumpMode::ON);
  this->run(30);
  this->heater.set_temperature(COLD);  // pool water arrives
  this->run(31);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, LosingTheTemperatureStopsHeating) {
  this->start_heating();
  this->heater.set_temperature(NAN);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.problem(), Problem::NO_TEMPERATURE);
  EXPECT_EQ(this->heater.status(), Status::WARNING_NO_TEMPERATURE);
  // The last good value is still shown
  EXPECT_FLOAT_EQ(this->heater.current_temperature(), COLD);
}

TEST_F(HeaterTest, LosingTheTemperatureIgnoresTheMinimumOnTime) {
  this->heater.set_min_on_time(180000);
  this->start_heating();
  this->heater.set_temperature(NAN);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterTest, TemperatureComingBackResumesHeating) {
  this->start_heating();
  this->heater.set_temperature(NAN);
  this->run(10);
  this->heater.set_temperature(COLD);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterTest, NoTemperatureIsNotAProblemWhileHeatIsOff) {
  this->heater.set_temperature(NAN);
  this->pump.set_mode(PumpMode::ON);
  this->run(120);
  EXPECT_FALSE(this->heater.has_problem());
}

// ── Cooldown ─────────────────────────────────────────────────────────────────

TEST_F(HeaterTest, PumpRunsOnForTheCooldownWhenItsScheduleEnds) {
  this->pump.set_schedule_count(1);
  this->pump.add_window(0, 12 * 60, 13 * 60, 60, EVERY_DAY);
  this->heater.set_heat(true);
  this->tick();
  this->run(3599);
  ASSERT_TRUE(this->heater.relay());

  this->run(1);  // 13:00: the schedule ends
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
  EXPECT_EQ(this->heater.status(), Status::COOLDOWN);
  EXPECT_TRUE(this->heater.cooling_down());

  this->run(599);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::IDLE);
  EXPECT_FALSE(this->heater.cooling_down());
}

TEST_F(HeaterTest, CooldownTimeIsConfigurable) {
  this->heater.set_cooldown_time(120000);
  this->start_heating();
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  this->run(119);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(HeaterTest, TheHeaterNeverKeepsThePumpOnByHeating) {
  // When the pump's own demand ends the heater must stop, not hold the pump on forever.
  this->heater.set_heat(true);
  this->tick();
  this->pump.run_for(120000, this->now);
  // The pump starts a second after the command and runs for 120 s from there
  this->run(120);
  ASSERT_TRUE(this->heater.relay());
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  this->run(601);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(HeaterTest, TurningThePumpOffStopsTheHeaterFirstAndWaitsForCooldown) {
  this->start_heating();
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
  this->run(599);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::OFF);
}

TEST_F(HeaterTest, NoCooldownWhenTheHeaterNeverFired) {
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(30);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(HeaterTest, PumpWithDemandOfItsOwnKeepsRunningThroughCooldown) {
  this->start_heating();
  this->heater.set_heat(false);
  this->run(1);
  EXPECT_TRUE(this->heater.cooling_down());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
  this->run(700);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(HeaterTest, HeaterCanFireAgainDuringCooldown) {
  this->start_heating();
  this->heater.set_temperature(30.0f);
  this->run(1);
  ASSERT_TRUE(this->heater.cooling_down());
  this->heater.set_temperature(COLD);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, ServiceModeSkipsCooldown) {
  this->start_heating();
  this->pool.set_service_mode(true);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->heater.status(), Status::SERVICE_MODE);
}

TEST_F(HeaterTest, PumpInterlockSkipsCooldown) {
  this->start_heating();
  this->pump.set_interlock(true);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(HeaterTest, HeaterInterlockStopsOnlyTheHeater) {
  this->start_heating();
  this->heater.set_interlock(true);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::INTERLOCK);
  EXPECT_TRUE(this->pump.relay());
  this->heater.set_interlock(false);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterTest, CooldownFollowsAHeaterInterlock) {
  this->heater.set_heat(true);
  this->tick();
  this->pump.run_for(3600000, this->now);
  this->run(120);
  ASSERT_TRUE(this->heater.relay());
  this->heater.set_interlock(true);
  this->run(1);
  this->pump.set_mode(PumpMode::OFF);
  this->run(60);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
}

// ── start_pump: a heater that may call for circulation itself ────────────────

class StartPumpTest : public HeaterTest {
 protected:
  void SetUp() override {
    HeaterTest::SetUp();
    this->heater.set_start_pump(true);
  }
};

TEST_F(StartPumpTest, StartsThePumpWhenHeatIsNeeded) {
  this->heater.set_heat(true);
  this->tick();
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_DOWNSTREAM);
  EXPECT_FALSE(this->heater.relay());
  this->run(59);
  EXPECT_FALSE(this->heater.relay());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(StartPumpTest, DoesNotStartThePumpAtTemperature) {
  this->heater.set_temperature(TARGET);
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->heater.status(), Status::IDLE);
}

TEST_F(StartPumpTest, ReadsTheTemperatureWithThePumpOff) {
  this->tick();
  EXPECT_FLOAT_EQ(this->heater.current_temperature(), COLD);
  this->heater.set_temperature(26.0f);
  this->run(1);
  EXPECT_FLOAT_EQ(this->heater.current_temperature(), 26.0f);
}

TEST_F(StartPumpTest, StopsThePumpAfterCooldownOnceAtTemperature) {
  this->heater.set_heat(true);
  this->tick();
  this->run(60);
  ASSERT_TRUE(this->heater.relay());
  this->heater.set_temperature(28.5f);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
  this->run(599);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(StartPumpTest, DoesNotStartThePumpWithoutATemperature) {
  this->heater.set_temperature(NAN);
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->heater.problem(), Problem::NO_TEMPERATURE);
}

TEST_F(StartPumpTest, DoesNotStartAPumpWhoseModeIsOff) {
  this->pump.set_mode(PumpMode::OFF);
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::WAITING_FOR_PUMP);
}

TEST_F(StartPumpTest, DoesNotStartThePumpUnderAHeaterInterlock) {
  this->heater.set_interlock(true);
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(StartPumpTest, DoesNotStartThePumpInServiceMode) {
  this->pool.set_service_mode(true);
  this->heater.set_heat(true);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_FALSE(this->heater.relay());
}

// ── Heater behind a downstream pump ──────────────────────────────────────────

TEST_F(PoolTest, HeaterOnADownstreamPumpUnwindsInOrder) {
  PumpCore main;
  PumpCore booster;
  HeaterCore heater;
  this->add(main);
  this->add(booster, &main);
  this->add(heater, booster);
  heater.set_target_temperature(TARGET);
  heater.set_temperature(COLD);
  heater.set_cooldown_time(120000);
  heater.set_heat(true);
  booster.set_mode(PumpMode::ON);
  this->tick();
  this->run(5 + 60);
  ASSERT_TRUE(heater.relay());

  main.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(heater.relay());
  EXPECT_TRUE(booster.relay());
  EXPECT_TRUE(main.relay());
  this->run(119);
  EXPECT_TRUE(booster.relay());
  this->run(1);  // cooldown over: the booster stops
  EXPECT_FALSE(booster.relay());
  EXPECT_TRUE(main.relay());
  this->run(5);  // the booster's run-on is over: the main pump stops
  EXPECT_FALSE(main.relay());
}

}  // namespace esphome::pool_control::testing
