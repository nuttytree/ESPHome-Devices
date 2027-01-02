// The pump's running state and what happens when a pump that is switched on is not running.

#include "pool_test.h"

namespace esphome::pool_control::testing {

class ProofTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->pump);
    this->pump.set_mode(PumpMode::ON);
  }

  void with_flow(Signal flow = Signal::OFF) {
    this->pump.set_has_flow_sensor(true);
    this->pump.set_flow(flow);
  }

  void with_current(Signal current = Signal::OFF) {
    this->pump.set_has_current_sensor(true);
    this->pump.set_current(current);
  }

  PumpCore pump;
};

// ── Which evidence is used ───────────────────────────────────────────────────

TEST_F(ProofTest, ProofIsFlowThenCurrentThenRelay) {
  EXPECT_EQ(this->pump.running_proof(), RunningProof::RELAY);
  this->with_current();
  EXPECT_EQ(this->pump.running_proof(), RunningProof::CURRENT);
  this->with_flow();
  EXPECT_EQ(this->pump.running_proof(), RunningProof::FLOW);
}

TEST_F(ProofTest, WithoutSensorsTheRelayIsTheProof) {
  this->tick();
  EXPECT_TRUE(this->pump.running());
  this->run(3600);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(ProofTest, FlowProvesRunning) {
  this->with_flow();
  this->tick();
  EXPECT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->pump.running());
  EXPECT_EQ(this->pump.status(), Status::STARTING);
  this->pump.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.running());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
}

TEST_F(ProofTest, CurrentProvesRunningWhenThereIsNoFlowSensor) {
  this->with_current();
  this->tick();
  EXPECT_FALSE(this->pump.running());
  this->pump.set_current(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.running());
}

TEST_F(ProofTest, WithBothSensorsCurrentAloneIsNotRunning) {
  this->with_flow();
  this->with_current(Signal::ON);
  this->tick();
  this->run(10);
  EXPECT_FALSE(this->pump.running());
}

TEST_F(ProofTest, FlowWithoutTheRelayIsNotRunning) {
  this->with_flow(Signal::ON);
  this->pump.set_mode(PumpMode::OFF);
  this->run(10);
  EXPECT_FALSE(this->pump.running());
}

TEST_F(ProofTest, AnUnknownFlowSignalIsNotRunning) {
  this->with_flow(Signal::UNKNOWN);
  this->run(10);
  EXPECT_FALSE(this->pump.running());
}

// ── Not running, default action: warn ────────────────────────────────────────

TEST_F(ProofTest, NoFlowAfterThePrimeTimeoutWarnsAndKeepsTheRelayOn) {
  this->with_flow();
  this->tick();
  this->run(29);
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::STARTING);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->pump.running());
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
  EXPECT_EQ(this->pump.status(), Status::WARNING_NO_FLOW);
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  // The warning does not escalate on its own
  this->run(3600);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
}

TEST_F(ProofTest, FlowReturningClearsTheWarning) {
  this->with_flow();
  this->tick();
  this->run(60);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
  this->pump.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
  EXPECT_EQ(this->pump.running_for(this->now), 0U);
}

TEST_F(ProofTest, AShortLossOfFlowIsIgnored) {
  this->with_flow(Signal::ON);
  this->tick();
  this->run(60);
  this->pump.set_flow(Signal::OFF);
  this->run(5);  // first seen missing after 1 s, so 4 s into the 5 s timeout
  EXPECT_TRUE(this->pump.running());
  this->pump.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.running_for(this->now), 66000U);
}

TEST_F(ProofTest, ALongLossOfFlowEndsRunning) {
  this->with_flow(Signal::ON);
  this->tick();
  this->run(60);
  this->pump.set_flow(Signal::OFF);
  this->run(6);
  EXPECT_FALSE(this->pump.running());
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
}

TEST_F(ProofTest, NoCurrentWarns) {
  this->with_current();
  this->tick();
  this->run(30);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.problem(), Problem::NO_CURRENT);
  EXPECT_EQ(this->pump.status(), Status::WARNING_NO_CURRENT);
}

TEST_F(ProofTest, ACurrentSensorThatStopsReportingIsSensorLost) {
  this->with_current(Signal::ON);
  this->tick();
  this->run(60);
  EXPECT_TRUE(this->pump.running());
  this->pump.set_current(Signal::UNKNOWN);
  this->run(6);
  EXPECT_FALSE(this->pump.running());
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.problem(), Problem::SENSOR_LOST);
  EXPECT_EQ(this->pump.status(), Status::WARNING_SENSOR_LOST);
}

TEST_F(ProofTest, TheWarningIsForgottenWhenThePumpStops) {
  this->with_flow();
  this->tick();
  this->run(60);
  this->pump.set_mode(PumpMode::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.has_problem());
}

// ── Flow without current ─────────────────────────────────────────────────────

TEST_F(ProofTest, FlowWithoutCurrentIsAWarningThatDoesNotStopThePump) {
  this->with_flow(Signal::ON);
  this->with_current(Signal::OFF);
  this->tick();
  // Not before the prime timeout: the current reading may lag the relay
  this->run(29);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::NO_CURRENT);
  EXPECT_EQ(this->pump.status(), Status::WARNING_NO_CURRENT);
  // The flow is the proof, so the pump still counts as running
  EXPECT_TRUE(this->pump.relay());
  EXPECT_TRUE(this->pump.running());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  this->run_minutes(60);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_TRUE(this->pump.running());
  this->pump.set_current(Signal::ON);
  this->run(1);
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
}

TEST_F(ProofTest, CurrentThatDropsOutBrieflyWhileWaterFlowsIsNoWarning) {
  this->with_flow(Signal::ON);
  this->with_current(Signal::ON);
  this->tick();
  this->run(120);
  this->pump.set_current(Signal::OFF);
  this->run(4);
  EXPECT_FALSE(this->pump.has_problem());
  this->pump.set_current(Signal::ON);
  this->run(1);
  this->pump.set_current(Signal::OFF);
  // The loss timeout counts from the latest drop, which the first tick after it sees
  this->run(5);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::NO_CURRENT);
}

TEST_F(ProofTest, ALostCurrentSensorIsNoWarningWhileWaterFlows) {
  this->with_flow(Signal::ON);
  this->with_current(Signal::UNKNOWN);
  this->tick();
  this->run_minutes(10);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(ProofTest, NoCurrentWarningIsForgottenWhenThePumpStops) {
  this->with_flow(Signal::ON);
  this->with_current(Signal::OFF);
  this->tick();
  this->run(60);
  ASSERT_EQ(this->pump.problem(), Problem::NO_CURRENT);
  this->pump.set_mode(PumpMode::OFF);
  this->pump.set_flow(Signal::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.has_problem());
  // And the next start gets the prime timeout again
  this->pump.set_mode(PumpMode::ON);
  this->pump.set_flow(Signal::ON);
  this->run(20);
  ASSERT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->pump.has_problem());
}

// ── Not running, action: fault ───────────────────────────────────────────────

class FaultTest : public ProofTest {
 protected:
  void SetUp() override {
    ProofTest::SetUp();
    this->with_flow();
    this->pump.set_not_running_action(NotRunningAction::FAULT);
  }
};

TEST_F(FaultTest, NoFlowStopsThePump) {
  this->tick();
  this->run(29);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
  EXPECT_EQ(this->pump.status(), Status::FAULT_NO_FLOW_RETRY);
}

TEST_F(FaultTest, LosingFlowWhileRunningStopsThePump) {
  this->pump.set_flow(Signal::ON);
  this->tick();
  this->run(120);
  this->pump.set_flow(Signal::OFF);
  this->run(5);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
}

TEST_F(FaultTest, RetriesAfterTheRetryDelay) {
  this->tick();
  this->run(30);
  EXPECT_FALSE(this->pump.relay());
  this->run(299);
  EXPECT_FALSE(this->pump.relay());
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_EQ(this->pump.status(), Status::STARTING);
}

TEST_F(FaultTest, ASuccessfulRetryRunsNormally) {
  this->tick();
  this->run(30 + 300);
  this->pump.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(FaultTest, LatchesAfterTheLastRetry) {
  this->tick();
  int starts = 1;
  bool last = this->pump.relay();
  for (int second = 0; second < 3600; second++) {
    this->run(1);
    if (this->pump.relay() && !last)
      starts++;
    last = this->pump.relay();
  }
  EXPECT_EQ(starts, 3);  // the first attempt and two retries
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
  EXPECT_EQ(this->pump.status(), Status::FAULT_NO_FLOW);
  this->run_minutes(24 * 60);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
}

TEST_F(FaultTest, MaxRetriesZeroLatchesAtOnce) {
  this->pump.set_max_retries(0);
  this->tick();
  this->run(30);
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
}

TEST_F(ProofTest, ResetDoesNothingWhileTheCurrentSensorIsStillLost) {
  this->with_current(Signal::ON);
  this->pump.set_not_running_action(NotRunningAction::FAULT);
  this->pump.set_max_retries(0);
  this->tick();
  this->run(60);
  this->pump.set_current(Signal::UNKNOWN);
  this->run(6);
  ASSERT_EQ(this->pump.fault_state(), FaultState::LATCHED);
  ASSERT_EQ(this->pump.problem(), Problem::SENSOR_LOST);
  // Starting the pump to find out what is already known would only fault it again
  EXPECT_FALSE(this->pump.reset_fault());
  this->run_minutes(10);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::FAULT_SENSOR_LOST);
  // Nor does the Off mode clear it
  this->pump.set_mode(PumpMode::OFF);
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
  this->pump.set_mode(PumpMode::ON);
  // With the sensor back the same reset works
  this->pump.set_current(Signal::OFF);
  EXPECT_TRUE(this->pump.reset_fault());
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(ProofTest, NoRetryWhileTheCurrentSensorIsStillLost) {
  this->with_current(Signal::ON);
  this->pump.set_not_running_action(NotRunningAction::FAULT);
  this->tick();
  this->run(60);
  this->pump.set_current(Signal::UNKNOWN);
  this->run(6);
  ASSERT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
  for (int second = 0; second < 3600; second++) {
    this->run(1);
    ASSERT_FALSE(this->pump.relay());
  }
  // No attempt was used up, so the retry is still to come
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
  EXPECT_EQ(this->pump.status(), Status::FAULT_SENSOR_LOST_RETRY);
  this->pump.set_current(Signal::OFF);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(FaultTest, ARestoredRetryWaitStartsItsWaitAgain) {
  // As after a restart: the pump had stopped for no flow and was waiting for its first retry
  this->pump.restore_fault(Problem::NO_FLOW, FaultState::RETRY_WAIT, 0, this->now);
  this->tick();
  this->run(299);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::FAULT_NO_FLOW_RETRY);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.retries(), 1);
}

TEST_F(FaultTest, ARestoredRetryWaitKeepsTheRetriesAlreadyUsed) {
  // One of the two retries was used before the restart, so one is left
  this->pump.restore_fault(Problem::NO_FLOW, FaultState::RETRY_WAIT, 1, this->now);
  this->tick();
  int starts = 0;
  bool last = this->pump.relay();
  for (int second = 0; second < 3600; second++) {
    this->run(1);
    if (this->pump.relay() && !last)
      starts++;
    last = this->pump.relay();
  }
  EXPECT_EQ(starts, 1);
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
}

TEST_F(FaultTest, RestoringNoFaultChangesNothing) {
  this->pump.restore_fault(Problem::NONE, FaultState::LATCHED, 2, 0);
  this->pump.restore_fault(Problem::NO_FLOW, FaultState::NONE, 2, 0);
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_EQ(this->pump.retries(), 0);
}

TEST_F(FaultTest, ResetClearsALatchedFault) {
  this->pump.set_max_retries(0);
  this->tick();
  this->run(30);
  this->pump.reset_fault();
  this->pump.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(FaultTest, ResetGivesBackTheRetries) {
  this->pump.set_max_retries(1);
  this->tick();
  this->run(30 + 300 + 30);
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
  this->pump.reset_fault();
  this->run(1 + 30);
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
}

TEST_F(FaultTest, ModeOffClearsALatchedFault) {
  this->pump.set_max_retries(0);
  this->tick();
  this->run(30);
  this->pump.set_mode(PumpMode::OFF);
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  this->run(1);
  EXPECT_EQ(this->pump.status(), Status::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(FaultTest, ALongGoodRunGivesBackTheRetries) {
  this->pump.set_max_retries(1);
  this->tick();
  this->run(30 + 300);  // one failure, now on the only retry
  this->pump.set_flow(Signal::ON);
  this->run(301);  // runs for longer than the retry delay
  this->pump.set_flow(Signal::OFF);
  this->run(6);
  // Without the good run in between this second failure would have latched
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
}

TEST_F(FaultTest, AShortGoodRunDoesNotGiveBackTheRetries) {
  this->pump.set_max_retries(1);
  this->tick();
  this->run(30 + 300);
  this->pump.set_flow(Signal::ON);
  this->run(60);
  this->pump.set_flow(Signal::OFF);
  this->run(6);
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
}

TEST_F(FaultTest, ARestoredFaultIsLatched) {
  this->pump.restore_fault(Problem::NO_FLOW);
  this->pump.set_flow(Signal::ON);
  this->run(600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
  EXPECT_EQ(this->pump.status(), Status::FAULT_NO_FLOW);
}

TEST_F(FaultTest, RestoringNoFaultDoesNothing) {
  EXPECT_FALSE(this->pump.restore_fault(Problem::NONE));
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
}

// Saved state is read back as raw bytes. Flash that was written by other firmware, or
// by a version with other numbers, must not stop a pump for a reason it cannot show.

TEST_F(FaultTest, ASavedReasonAPumpCannotHaveIsNotRestored) {
  for (const Problem reason : {Problem::UNEXPECTED_FLOW, Problem::UNEXPECTED_CURRENT, Problem::NO_TEMPERATURE,
                               Problem::HIGH_RETURN_TEMPERATURE, Problem::MAX_HEATING_TIME, Problem::NOT_HEATING,
                               Problem::RELAY_MISMATCH, static_cast<Problem>(0x7F), static_cast<Problem>(0xFF)}) {
    EXPECT_FALSE(this->pump.restore_fault(reason)) << "reason " << int(reason);
    EXPECT_FALSE(this->pump.restore_fault(reason, FaultState::RETRY_WAIT, 1, this->now)) << "reason " << int(reason);
  }
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.retries(), 0);
  this->pump.set_flow(Signal::ON);
  this->tick();
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(FaultTest, ASavedFaultStateThatDoesNotExistIsNotRestored) {
  for (const uint8_t state : {uint8_t{3}, uint8_t{0x7F}, uint8_t{0xFF}}) {
    EXPECT_FALSE(this->pump.restore_fault(Problem::NO_FLOW, static_cast<FaultState>(state), 0, this->now))
        << "state " << int(state);
  }
  EXPECT_FALSE(this->pump.restore_fault(Problem::NO_FLOW, FaultState::NONE, 0, this->now));
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(FaultTest, EveryReasonAPumpFaultsForIsRestored) {
  for (const Problem reason : {Problem::NO_FLOW, Problem::NO_CURRENT, Problem::SENSOR_LOST}) {
    EXPECT_TRUE(this->pump.restore_fault(reason)) << "reason " << int(reason);
    EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
    EXPECT_EQ(this->pump.problem(), reason);
  }
}

TEST_F(FaultTest, MoreSavedRetriesThanAreAllowedCountAsAllUsed) {
  this->pump.set_max_retries(2);
  this->pump.set_retry_delay(3000);
  EXPECT_TRUE(this->pump.restore_fault(Problem::NO_FLOW, FaultState::RETRY_WAIT, 0xFF, this->now));
  EXPECT_EQ(this->pump.retries(), 2);
  // It still gets the retry it was waiting for, and that is the last one
  this->tick();
  this->run(3);
  EXPECT_TRUE(this->pump.relay());
  this->run(30);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
}

TEST_F(FaultTest, NoCurrentFaultsWhenCurrentIsTheProof) {
  this->pump.set_has_flow_sensor(false);
  this->with_current();
  this->tick();
  this->run(30);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.problem(), Problem::NO_CURRENT);
  EXPECT_EQ(this->pump.status(), Status::FAULT_NO_CURRENT_RETRY);
}

// ── Both sensors: current without flow is always a fault ─────────────────────

class DryRunTest : public ProofTest {
 protected:
  void SetUp() override {
    ProofTest::SetUp();
    this->with_flow();
    this->with_current();
    // The default action. Running dry must fault regardless of it.
    this->pump.set_not_running_action(NotRunningAction::WARN);
  }
};

TEST_F(DryRunTest, CurrentWithoutFlowAtStartFaults) {
  this->pump.set_current(Signal::ON);
  this->tick();
  this->run(29);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
}

TEST_F(DryRunTest, LosingFlowWithCurrentStillDrawnFaults) {
  this->pump.set_flow(Signal::ON);
  this->pump.set_current(Signal::ON);
  this->tick();
  this->run(600);
  this->pump.set_flow(Signal::OFF);
  this->run(5);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
}

TEST_F(DryRunTest, NoFlowAndNoCurrentOnlyWarns) {
  // The disconnect switch is off: the relay is on but the motor is not powered.
  this->tick();
  this->run(30);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
  this->run(3600);
  EXPECT_TRUE(this->pump.relay());
}

TEST_F(DryRunTest, SwitchingTheDisconnectOffWhileRunningOnlyWarns) {
  this->pump.set_flow(Signal::ON);
  this->pump.set_current(Signal::ON);
  this->tick();
  this->run(600);
  this->pump.set_flow(Signal::OFF);
  this->pump.set_current(Signal::OFF);
  this->run(60);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_FALSE(this->pump.running());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_EQ(this->pump.status(), Status::WARNING_NO_FLOW);
}

TEST_F(DryRunTest, SwitchingTheDisconnectBackOnResumes) {
  this->tick();
  this->run(120);  // warned: disconnect off
  this->pump.set_current(Signal::ON);
  this->run(2);
  this->pump.set_flow(Signal::ON);
  this->run(1);
  EXPECT_TRUE(this->pump.running());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(DryRunTest, CurrentAppearingWithoutFlowAfterAWarningFaults) {
  this->tick();
  this->run(120);  // warned: disconnect off
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  this->pump.set_current(Signal::ON);  // powered again, but the pump does not prime
  this->run(5);
  EXPECT_TRUE(this->pump.relay());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::RETRY_WAIT);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
}

TEST_F(DryRunTest, ABlipOfCurrentAfterAWarningDoesNotFault) {
  this->tick();
  this->run(120);
  this->pump.set_current(Signal::ON);
  this->run(3);
  this->pump.set_current(Signal::OFF);
  this->run(60);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
}

TEST_F(DryRunTest, AnUnknownCurrentFallsBackToTheConfiguredAction) {
  this->pump.set_current(Signal::UNKNOWN);
  this->tick();
  this->run(30);
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
}

TEST_F(DryRunTest, DryRunFaultRetriesAndLatches) {
  this->pump.set_current(Signal::ON);
  this->tick();
  this->run(3600);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::LATCHED);
}

// ── Signs of life while the pump is off ──────────────────────────────────────

TEST_F(ProofTest, FlowWhileOffWarnsAfterTheTimeout) {
  this->with_flow();
  this->pump.set_mode(PumpMode::AUTO);
  this->tick();
  this->pump.set_flow(Signal::ON);
  this->run(29);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_FLOW);
  EXPECT_EQ(this->pump.status(), Status::WARNING_UNEXPECTED_FLOW);
  this->pump.set_flow(Signal::OFF);
  this->run(1);
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::IDLE);
}

TEST_F(ProofTest, CurrentWhileOffWarns) {
  this->with_current();
  this->pump.set_mode(PumpMode::AUTO);
  this->tick();
  this->pump.set_current(Signal::ON);
  this->run(30);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_CURRENT);
  EXPECT_EQ(this->pump.status(), Status::WARNING_UNEXPECTED_CURRENT);
}

TEST_F(ProofTest, CurrentWhileOffHasItsOwnTimeout) {
  this->with_flow();
  this->with_current();
  this->pump.set_unexpected_flow_timeout(30000);
  this->pump.set_unexpected_current_timeout(5000);
  this->pump.set_mode(PumpMode::AUTO);
  this->tick();
  this->pump.set_current(Signal::ON);
  this->run(4);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_CURRENT);
}

TEST_F(ProofTest, FlowWhileOffIsNotHeldToTheCurrentTimeout) {
  this->with_flow();
  this->with_current();
  this->pump.set_unexpected_flow_timeout(30000);
  this->pump.set_unexpected_current_timeout(5000);
  this->pump.set_mode(PumpMode::AUTO);
  this->tick();
  this->pump.set_flow(Signal::ON);
  this->run(29);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_FLOW);
}

TEST_F(ProofTest, CurrentWhileOffShowsWhileFlowIsStillCoasting) {
  // A contactor that has welded shut: water and current both carry on after the stop
  this->with_flow(Signal::ON);
  this->with_current(Signal::ON);
  this->pump.set_unexpected_flow_timeout(30000);
  this->pump.set_unexpected_current_timeout(5000);
  this->tick();
  this->run(60);
  this->pump.set_mode(PumpMode::OFF);
  // The relay opens on the next tick, and the timeouts count from there
  this->run(5);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_CURRENT);
  this->run(24);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_CURRENT);
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_FLOW);
}

TEST_F(ProofTest, FlowCoastingDownAfterAStopIsNotAWarning) {
  this->with_flow(Signal::ON);
  this->tick();
  this->run(60);
  this->pump.set_mode(PumpMode::OFF);
  this->run(20);
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::OFF);
}

TEST_F(ProofTest, FlowWhileOffDoesNotHideServiceMode) {
  this->with_flow(Signal::ON);
  this->pool.set_service_mode(true);
  this->run(60);
  EXPECT_EQ(this->pump.problem(), Problem::UNEXPECTED_FLOW);
  EXPECT_EQ(this->pump.status(), Status::SERVICE_MODE);
}

}  // namespace esphome::pool_control::testing
