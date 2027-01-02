#include <cmath>

#include "pool_test.h"

namespace esphome::pool_control::testing {

// The heater checks that need a sensor in the water leaving the heater, the limit on
// continuous heating, and the latched fault they raise.

static constexpr float COLD = 25.0f;
static constexpr float TARGET = 28.0f;
static constexpr float MAX_RETURN = 40.0f;

class HeaterFaultTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->pump);
    this->add(this->heater, this->pump);
    this->heater.set_target_temperature(TARGET);
    this->heater.set_temperature(COLD);
    this->heater.set_has_return_sensor(true);
    this->heater.set_max_return_temperature(MAX_RETURN);
    // Comfortably warmer than the inlet, so only the test at hand raises anything
    this->heater.set_return_temperature(COLD + 5.0f);
  }

  /// Pump on by its mode, heater in heat mode and firing.
  void start_heating() {
    this->pump.set_mode(PumpMode::ON);
    this->heater.set_heat(true);
    this->tick();
    this->run(60);
    ASSERT_TRUE(this->heater.relay());
  }

  /// Fire the heater and trip the return temperature limit.
  void trip() {
    this->start_heating();
    this->heater.set_return_temperature(MAX_RETURN + 0.5f);
    this->run(1);
    ASSERT_TRUE(this->heater.has_fault());
    this->heater.set_return_temperature(COLD + 5.0f);
  }

  PumpCore pump;
  HeaterCore heater;
};

// ── Return temperature limit ─────────────────────────────────────────────────

TEST_F(HeaterFaultTest, HeatsNormallyBelowTheLimit) {
  this->start_heating();
  this->run_minutes(30);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterFaultTest, FaultsAboveTheReturnTemperatureLimit) {
  this->start_heating();
  this->heater.set_return_temperature(MAX_RETURN + 0.5f);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_EQ(this->heater.problem(), Problem::HIGH_RETURN_TEMPERATURE);
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
}

TEST_F(HeaterFaultTest, ExactlyAtTheLimitIsNotAFault) {
  this->start_heating();
  this->heater.set_return_temperature(MAX_RETURN);
  this->run(60);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, TheLimitIgnoresTheMinimumOnTime) {
  this->heater.set_min_on_time(600000);
  this->start_heating();
  this->heater.set_return_temperature(MAX_RETURN + 0.5f);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterFaultTest, NoLimitWithoutAReturnSensor) {
  this->heater.set_has_return_sensor(false);
  this->start_heating();
  this->heater.set_return_temperature(90.0f);
  this->run(60);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, NoLimitWhenItIsNotSet) {
  this->heater.set_max_return_temperature(NAN);
  this->start_heating();
  this->heater.set_return_temperature(90.0f);
  this->run(60);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, HotReturnWaterWhileNotFiringIsNotAFault) {
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_return_temperature(MAX_RETURN + 10.0f);
  this->tick();
  this->run_minutes(10);
  EXPECT_FALSE(this->heater.has_fault());
  EXPECT_EQ(this->heater.status(), Status::OFF);
}

// ── The latched fault ────────────────────────────────────────────────────────

TEST_F(HeaterFaultTest, FaultStaysAfterTheCauseIsGone) {
  this->trip();
  this->run_minutes(120);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
}

TEST_F(HeaterFaultTest, FaultedHeaterStillCoolsDown) {
  this->trip();
  EXPECT_TRUE(this->heater.cooling_down());
  // Nothing else wants the pump any more
  this->pump.set_mode(PumpMode::AUTO);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
  this->run_minutes(10);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(HeaterFaultTest, ResetLetsTheHeaterFireAgain) {
  this->trip();
  this->heater.reset_fault();
  this->run(1);
  EXPECT_FALSE(this->heater.has_fault());
  EXPECT_TRUE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterFaultTest, ResetRespectsTheMinimumOffTime) {
  this->heater.set_min_off_time(180000);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(180);
  ASSERT_TRUE(this->heater.relay());
  this->heater.set_return_temperature(MAX_RETURN + 0.5f);
  this->run(1);
  this->heater.set_return_temperature(COLD + 5.0f);
  this->heater.reset_fault();
  this->run(179);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::MINIMUM_OFF_TIME);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterFaultTest, SwitchingHeatOffClearsTheFault) {
  this->trip();
  this->heater.set_heat(false);
  EXPECT_FALSE(this->heater.has_fault());
  this->heater.set_heat(true);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
}

TEST_F(HeaterFaultTest, SwitchingHeatOnAgainDoesNotClearTheFault) {
  this->trip();
  this->heater.set_heat(true);
  this->run(60);
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterFaultTest, ASavedReasonAHeaterCannotLatchIsNotRestored) {
  for (const Problem reason :
       {Problem::NONE, Problem::NO_FLOW, Problem::NO_CURRENT, Problem::UNEXPECTED_FLOW, Problem::UNEXPECTED_CURRENT,
        Problem::NO_TEMPERATURE, Problem::RELAY_MISMATCH, static_cast<Problem>(0x7F), static_cast<Problem>(0xFF)}) {
    EXPECT_FALSE(this->heater.restore_fault(reason)) << "reason " << int(reason);
  }
  EXPECT_FALSE(this->heater.has_fault());
  this->start_heating();
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterFaultTest, EveryReasonAHeaterLatchesIsRestored) {
  for (const Problem reason :
       {Problem::HIGH_RETURN_TEMPERATURE, Problem::MAX_HEATING_TIME, Problem::NOT_HEATING, Problem::SENSOR_LOST}) {
    EXPECT_TRUE(this->heater.restore_fault(reason)) << "reason " << int(reason);
    EXPECT_TRUE(this->heater.has_fault());
    EXPECT_EQ(this->heater.problem(), reason);
  }
}

TEST_F(HeaterFaultTest, RestoredFaultBlocksHeatingFromTheStart) {
  this->heater.restore_fault(Problem::HIGH_RETURN_TEMPERATURE);
  // The climate entity restores its mode after the fault: off first, as at boot, then heat
  this->heater.set_heat(false);
  this->heater.set_heat(true);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run_minutes(10);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
}

TEST_F(HeaterFaultTest, FaultedHeaterDoesNotCallForItsPump) {
  this->heater.set_start_pump(true);
  this->heater.restore_fault(Problem::MAX_HEATING_TIME);
  this->heater.set_heat(true);
  this->tick();
  this->run_minutes(5);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->heater.status(), Status::FAULT_MAX_HEATING_TIME);
}

TEST_F(HeaterFaultTest, ServiceModeIsShownAheadOfTheFault) {
  this->trip();
  this->pool.set_service_mode(true);
  this->run(1);
  EXPECT_EQ(this->heater.status(), Status::SERVICE_MODE);
  EXPECT_EQ(this->heater.problem(), Problem::HIGH_RETURN_TEMPERATURE);
  this->pool.set_service_mode(false);
  this->run(1);
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
}

TEST_F(HeaterFaultTest, StopAllClearsTheFault) {
  this->trip();
  this->pool.stop_all(this->now);
  EXPECT_FALSE(this->heater.has_fault());
  EXPECT_FALSE(this->heater.heat());
  EXPECT_EQ(this->heater.status(), Status::OFF);
}

// ── Not heating ──────────────────────────────────────────────────────────────

TEST_F(HeaterFaultTest, WarnsWhenTheReturnWaterIsNoWarmerAfterTheIgnitionTimeout) {
  this->heater.set_return_temperature(COLD + 0.2f);
  this->start_heating();
  this->run(299);
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
  this->run(1);
  EXPECT_EQ(this->heater.problem(), Problem::NOT_HEATING);
  EXPECT_EQ(this->heater.status(), Status::WARNING_NOT_HEATING);
  // A warning, not a fault: the heater keeps trying
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, NoWarningWhenTheReturnWaterIsWarmer) {
  this->heater.set_return_temperature(COLD + 1.2f);
  this->start_heating();
  this->run_minutes(30);
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, NotHeatingWarningClearsWhenTheRiseAppears) {
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(6);
  ASSERT_EQ(this->heater.problem(), Problem::NOT_HEATING);
  this->heater.set_return_temperature(COLD + 5.0f);
  this->run(1);
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterFaultTest, NotHeatingWarningClearsWhenTheHeaterStops) {
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(6);
  ASSERT_EQ(this->heater.problem(), Problem::NOT_HEATING);
  this->heater.set_heat(false);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, IgnitionTimeoutCountsFromEachFiring) {
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(6);
  ASSERT_EQ(this->heater.problem(), Problem::NOT_HEATING);
  this->heater.set_heat(false);
  this->run(1);
  this->heater.set_heat(true);
  this->run(1);
  ASSERT_TRUE(this->heater.relay());
  this->run(298);
  EXPECT_FALSE(this->heater.has_problem());
  this->run(2);
  EXPECT_EQ(this->heater.problem(), Problem::NOT_HEATING);
}

TEST_F(HeaterFaultTest, IgnitionTimeoutIsConfigurable) {
  this->heater.set_ignition_timeout(60000);
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run(59);
  EXPECT_FALSE(this->heater.has_problem());
  this->run(1);
  EXPECT_EQ(this->heater.problem(), Problem::NOT_HEATING);
}

TEST_F(HeaterFaultTest, MinimumRiseIsConfigurable) {
  this->heater.set_min_temperature_rise(3.0f);
  this->heater.set_return_temperature(COLD + 2.5f);
  this->start_heating();
  this->run_minutes(6);
  EXPECT_EQ(this->heater.problem(), Problem::NOT_HEATING);
  this->heater.set_return_temperature(COLD + 3.0f);
  this->run(1);
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, NoNotHeatingWarningWithoutAReturnSensor) {
  this->heater.set_has_return_sensor(false);
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(30);
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, WarnsAtOnceWhenTheReturnSensorIsLostWhileFiring) {
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  EXPECT_EQ(this->heater.problem(), Problem::SENSOR_LOST);
  EXPECT_EQ(this->heater.status(), Status::WARNING_SENSOR_LOST);
  EXPECT_TRUE(this->heater.relay());
  this->heater.set_return_temperature(COLD + 5.0f);
  this->run(1);
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, LostReturnSensorIsNoProblemWhileNotFiring) {
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_return_temperature(NAN);
  this->tick();
  this->run_minutes(5);
  EXPECT_FALSE(this->heater.has_problem());
}

// ── Not heating, as a fault ──────────────────────────────────────────────────

TEST_F(HeaterFaultTest, NotHeatingStopsTheHeaterWhenSetToFault) {
  this->heater.set_not_heating_fault(true);
  this->heater.set_return_temperature(COLD + 0.2f);
  this->start_heating();
  this->run(299);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_EQ(this->heater.problem(), Problem::NOT_HEATING);
  EXPECT_EQ(this->heater.status(), Status::FAULT_NOT_HEATING);
}

TEST_F(HeaterFaultTest, NotHeatingFaultIgnoresTheMinimumOnTime) {
  this->heater.set_not_heating_fault(true);
  this->heater.set_min_on_time(1800000);
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(5);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterFaultTest, NotHeatingFaultStaysUntilReset) {
  this->heater.set_not_heating_fault(true);
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(5);
  ASSERT_TRUE(this->heater.has_fault());
  // It does not try again on its own, however long it is left
  this->run_minutes(24 * 60);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::FAULT_NOT_HEATING);
  this->heater.reset_fault();
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, NotHeatingFaultStillCoolsDown) {
  this->heater.set_not_heating_fault(true);
  this->heater.set_return_temperature(COLD);
  this->start_heating();
  this->run_minutes(5);
  ASSERT_TRUE(this->heater.has_fault());
  EXPECT_TRUE(this->heater.cooling_down());
  this->pump.set_mode(PumpMode::AUTO);
  this->run(1);
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
}

TEST_F(HeaterFaultTest, NoNotHeatingFaultWhenTheWaterIsWarmer) {
  this->heater.set_not_heating_fault(true);
  this->start_heating();
  this->run_minutes(60);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, LostReturnSensorOnlyWarnsEvenWhenNotHeatingFaults) {
  this->heater.set_not_heating_fault(true);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run_minutes(10);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
  EXPECT_EQ(this->heater.problem(), Problem::SENSOR_LOST);
}

TEST_F(HeaterFaultTest, RestoredNotHeatingFaultBlocksHeating) {
  this->heater.restore_fault(Problem::NOT_HEATING);
  this->heater.set_heat(true);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run_minutes(10);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::FAULT_NOT_HEATING);
}

// ── Return sensor lost, as a fault ───────────────────────────────────────────

TEST_F(HeaterFaultTest, LostReturnSensorStopsTheHeaterWhenSetToFault) {
  this->heater.set_return_sensor_lost_fault(true);
  this->start_heating();
  this->run_minutes(10);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
  // The caller passes NaN once the sensor has been silent for its timeout
  this->heater.set_return_temperature(NAN);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_EQ(this->heater.problem(), Problem::SENSOR_LOST);
  EXPECT_EQ(this->heater.status(), Status::FAULT_SENSOR_LOST);
}

TEST_F(HeaterFaultTest, LostReturnSensorFaultIgnoresTheMinimumOnTime) {
  this->heater.set_return_sensor_lost_fault(true);
  this->heater.set_min_on_time(1800000);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterFaultTest, LostReturnSensorFaultStaysUntilReset) {
  this->heater.set_return_sensor_lost_fault(true);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  ASSERT_TRUE(this->heater.has_fault());
  // The sensor is back, but the fault is latched however long it is left
  this->heater.set_return_temperature(COLD + 5.0f);
  this->run_minutes(24 * 60);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::FAULT_SENSOR_LOST);
  this->heater.reset_fault();
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterFaultTest, ResetDoesNothingWhileTheReturnSensorIsStillLost) {
  this->heater.set_return_sensor_lost_fault(true);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  ASSERT_TRUE(this->heater.has_fault());
  // Firing the heater to find out what is already known would only fault it again
  EXPECT_FALSE(this->heater.reset_fault());
  for (int second = 0; second < 600; second++) {
    this->run(1);
    ASSERT_FALSE(this->heater.relay());
  }
  EXPECT_EQ(this->heater.status(), Status::FAULT_SENSOR_LOST);
  // With the sensor back the same reset works
  this->heater.set_return_temperature(COLD + 5.0f);
  EXPECT_TRUE(this->heater.reset_fault());
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, ResetDoesNothingWhileTheReturnWaterIsStillTooHot) {
  this->start_heating();
  this->heater.set_return_temperature(MAX_RETURN + 0.5f);
  this->run(1);
  ASSERT_TRUE(this->heater.has_fault());
  EXPECT_FALSE(this->heater.reset_fault());
  this->run_minutes(10);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
  // A reading that has gone missing no longer shows the cause
  this->heater.set_return_temperature(NAN);
  EXPECT_TRUE(this->heater.reset_fault());
}

TEST_F(HeaterFaultTest, ResetOfOtherFaultsDoesNotLookAtTheReturnSensor) {
  this->heater.set_return_sensor_lost_fault(true);
  this->heater.restore_fault(Problem::NOT_HEATING);
  this->heater.set_return_temperature(NAN);
  EXPECT_TRUE(this->heater.reset_fault());
}

TEST_F(HeaterFaultTest, ALostReturnSensorFaultCanBeResetOnceItOnlyWarns) {
  // Saved as a fault, then the configuration was changed back to warn
  this->heater.restore_fault(Problem::SENSOR_LOST);
  this->heater.set_return_temperature(NAN);
  EXPECT_TRUE(this->heater.reset_fault());
}

TEST_F(HeaterFaultTest, DoesNotFireWithoutAReturnReadingWhenLosingItFaults) {
  this->heater.set_return_sensor_lost_fault(true);
  // As after a restart: the sensor has not published yet
  this->heater.set_return_temperature(NAN);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  for (int second = 0; second < 600; second++) {
    this->run(1);
    ASSERT_FALSE(this->heater.relay());
  }
  // Nothing is latched: the heater is only waiting
  EXPECT_FALSE(this->heater.has_fault());
  EXPECT_EQ(this->heater.problem(), Problem::SENSOR_LOST);
  EXPECT_EQ(this->heater.status(), Status::WARNING_SENSOR_LOST);
  this->heater.set_return_temperature(COLD);
  this->run(1);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::HEATING);
}

TEST_F(HeaterFaultTest, FiresWithoutAReturnReadingWhenLosingItOnlyWarns) {
  this->heater.set_return_temperature(NAN);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(60);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_EQ(this->heater.status(), Status::WARNING_SENSOR_LOST);
}

TEST_F(HeaterFaultTest, LostReturnSensorFaultStillCoolsDown) {
  this->heater.set_return_sensor_lost_fault(true);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  ASSERT_TRUE(this->heater.has_fault());
  EXPECT_TRUE(this->heater.cooling_down());
  this->pump.set_mode(PumpMode::AUTO);
  this->run(1);
  EXPECT_EQ(this->pump.status(), Status::RUNNING_COOLDOWN);
}

TEST_F(HeaterFaultTest, SwitchingHeatOffClearsTheLostReturnSensorFault) {
  this->heater.set_return_sensor_lost_fault(true);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  ASSERT_TRUE(this->heater.has_fault());
  this->heater.set_return_temperature(COLD + 5.0f);
  this->heater.set_heat(false);
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, SwitchingHeatOffKeepsTheFaultWhileTheReturnSensorIsStillLost) {
  this->heater.set_return_sensor_lost_fault(true);
  this->start_heating();
  this->heater.set_return_temperature(NAN);
  this->run(1);
  ASSERT_TRUE(this->heater.has_fault());
  this->heater.set_heat(false);
  EXPECT_FALSE(this->heater.heat());
  EXPECT_TRUE(this->heater.has_fault());
  this->run(1);
  EXPECT_EQ(this->heater.status(), Status::FAULT_SENSOR_LOST);
}

TEST_F(HeaterFaultTest, LostReturnSensorIsNoFaultWhileNotFiring) {
  this->heater.set_return_sensor_lost_fault(true);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_return_temperature(NAN);
  this->tick();
  // Heat mode off
  this->run_minutes(5);
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::OFF);
  // Heat mode on, at temperature
  this->heater.set_temperature(TARGET + 1.0f);
  this->heater.set_heat(true);
  this->run_minutes(5);
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::IDLE);
}

TEST_F(HeaterFaultTest, NoLostReturnSensorFaultWithoutAReturnSensor) {
  this->heater.set_has_return_sensor(false);
  this->heater.set_return_sensor_lost_fault(true);
  this->heater.set_return_temperature(NAN);
  this->start_heating();
  this->run_minutes(30);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_problem());
}

TEST_F(HeaterFaultTest, RestoredLostReturnSensorFaultBlocksHeating) {
  this->heater.set_return_sensor_lost_fault(true);
  this->heater.restore_fault(Problem::SENSOR_LOST);
  this->heater.set_heat(true);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run_minutes(10);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_TRUE(this->heater.has_fault());
  EXPECT_EQ(this->heater.status(), Status::FAULT_SENSOR_LOST);
}

// ── Maximum continuous heating time ──────────────────────────────────────────

TEST_F(HeaterFaultTest, HeatsWithoutATimeLimitByDefault) {
  this->start_heating();
  this->run_minutes(24 * 60);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, FaultsAfterTheMaximumHeatingTime) {
  this->heater.set_max_heating_time(3600000);
  this->start_heating();
  this->run(3599);
  EXPECT_TRUE(this->heater.relay());
  this->run(1);
  EXPECT_FALSE(this->heater.relay());
  EXPECT_EQ(this->heater.problem(), Problem::MAX_HEATING_TIME);
  EXPECT_EQ(this->heater.status(), Status::FAULT_MAX_HEATING_TIME);
  this->run_minutes(60);
  EXPECT_FALSE(this->heater.relay());
}

TEST_F(HeaterFaultTest, ABreakInHeatingRestartsTheTimeLimit) {
  this->heater.set_max_heating_time(3600000);
  this->start_heating();
  this->run_minutes(40);
  this->heater.set_temperature(TARGET + 1.0f);
  this->heater.set_return_temperature(TARGET + 6.0f);
  this->run(1);
  ASSERT_FALSE(this->heater.relay());
  this->heater.set_temperature(COLD);
  this->heater.set_return_temperature(COLD + 5.0f);
  this->run(1);
  ASSERT_TRUE(this->heater.relay());
  this->run_minutes(40);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(HeaterFaultTest, ProblemNamesAreStable) {
  // Latched faults are saved by number, and automations compare the names
  EXPECT_EQ(static_cast<uint8_t>(Problem::SENSOR_LOST), 3);
  EXPECT_EQ(static_cast<uint8_t>(Problem::NO_TEMPERATURE), 6);
  EXPECT_EQ(static_cast<uint8_t>(Problem::HIGH_RETURN_TEMPERATURE), 7);
  EXPECT_EQ(static_cast<uint8_t>(Problem::MAX_HEATING_TIME), 8);
  EXPECT_EQ(static_cast<uint8_t>(Problem::NOT_HEATING), 9);
  EXPECT_STREQ(status_to_string(Status::FAULT_NOT_HEATING), "Fault: not heating");
  EXPECT_STREQ(status_to_string(Status::FAULT_SENSOR_LOST), "Fault: sensor lost");
  EXPECT_STREQ(problem_to_string(Problem::SENSOR_LOST), "sensor_lost");
  EXPECT_STREQ(problem_to_string(Problem::HIGH_RETURN_TEMPERATURE), "high_return_temperature");
  EXPECT_STREQ(problem_to_string(Problem::MAX_HEATING_TIME), "max_heating_time");
  EXPECT_STREQ(problem_to_string(Problem::NOT_HEATING), "not_heating");
  EXPECT_STREQ(problem_to_string(Problem::RELAY_MISMATCH), "relay_mismatch");
  EXPECT_STREQ(status_to_string(Status::FAULT_HIGH_RETURN_TEMPERATURE), "Fault: return temperature too high");
  EXPECT_STREQ(status_to_string(Status::FAULT_MAX_HEATING_TIME), "Fault: heated for too long");
  EXPECT_STREQ(status_to_string(Status::WARNING_NOT_HEATING), "Warning: not heating");
  EXPECT_STREQ(status_to_string(Status::WARNING_RELAY_MISMATCH), "Warning: relay state mismatch");
}

}  // namespace esphome::pool_control::testing
