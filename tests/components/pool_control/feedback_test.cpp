#include "pool_test.h"

namespace esphome::pool_control::testing {

// The relay feedback input: a contactor auxiliary contact or a read-back of the output. When
// it disagrees with the relay for the feedback timeout (5 s by default), that is a warning.

class FeedbackTest : public PoolTest {
 protected:
  void SetUp() override {
    PoolTest::SetUp();
    this->add(this->pump);
    this->add(this->heater, this->pump);
    this->heater.set_target_temperature(28.0f);
    this->heater.set_temperature(25.0f);
  }

  PumpCore pump;
  HeaterCore heater;
};

TEST_F(FeedbackTest, NoFeedbackInputMeansNoMismatch) {
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run_minutes(10);
  EXPECT_FALSE(this->pump.relay_mismatch());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(FeedbackTest, AgreeingFeedbackIsNoProblem) {
  this->pump.set_feedback(Signal::OFF);
  this->tick();
  this->run(60);
  EXPECT_FALSE(this->pump.has_problem());
  this->pump.set_mode(PumpMode::ON);
  this->pump.set_feedback(Signal::ON);
  this->run(60);
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
}

TEST_F(FeedbackTest, WarnsWhenTheRelayDidNotClose) {
  this->pump.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(4);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_TRUE(this->pump.relay_mismatch());
  EXPECT_EQ(this->pump.problem(), Problem::RELAY_MISMATCH);
  EXPECT_EQ(this->pump.status(), Status::WARNING_RELAY_MISMATCH);
  // A warning only: the controller keeps asking for the relay
  EXPECT_TRUE(this->pump.relay());
  EXPECT_EQ(this->pump.fault_state(), FaultState::NONE);
}

TEST_F(FeedbackTest, WarnsWhenTheRelayDidNotOpen) {
  this->pump.set_mode(PumpMode::OFF);
  this->pump.set_feedback(Signal::ON);
  this->tick();
  this->run(4);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_EQ(this->pump.problem(), Problem::RELAY_MISMATCH);
  EXPECT_EQ(this->pump.status(), Status::WARNING_RELAY_MISMATCH);
  EXPECT_FALSE(this->pump.relay());
}

TEST_F(FeedbackTest, WarningClearsWhenTheFeedbackAgreesAgain) {
  this->pump.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  ASSERT_TRUE(this->pump.relay_mismatch());
  this->pump.set_feedback(Signal::ON);
  this->run(1);
  EXPECT_FALSE(this->pump.relay_mismatch());
  EXPECT_FALSE(this->pump.has_problem());
  EXPECT_EQ(this->pump.status(), Status::RUNNING_MANUAL);
}

TEST_F(FeedbackTest, FeedbackThatLagsTheRelayBrieflyIsNoProblem) {
  this->pump.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(3);
  this->pump.set_feedback(Signal::ON);
  this->run(60);
  EXPECT_FALSE(this->pump.has_problem());
  // A second, separate disagreement starts its own count, from the tick that first sees it
  this->pump.set_feedback(Signal::OFF);
  this->run(5);
  EXPECT_FALSE(this->pump.has_problem());
  this->run(1);
  EXPECT_TRUE(this->pump.relay_mismatch());
}

TEST_F(FeedbackTest, FeedbackTimeoutIsConfigurable) {
  this->pump.set_feedback_timeout(20000);
  this->pump.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(19);
  EXPECT_FALSE(this->pump.relay_mismatch());
  this->run(1);
  EXPECT_TRUE(this->pump.relay_mismatch());
}

TEST_F(FeedbackTest, UnknownFeedbackIsNotAMismatch) {
  this->pump.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  ASSERT_TRUE(this->pump.relay_mismatch());
  this->pump.set_feedback(Signal::UNKNOWN);
  this->run(60);
  EXPECT_FALSE(this->pump.relay_mismatch());
  EXPECT_FALSE(this->pump.has_problem());
}

TEST_F(FeedbackTest, AStuckRelayIsShownInServiceMode) {
  this->pump.set_mode(PumpMode::ON);
  this->pump.set_feedback(Signal::ON);
  this->tick();
  this->run(30);
  this->pool.set_service_mode(true);
  this->run(1);
  ASSERT_FALSE(this->pump.relay());
  EXPECT_EQ(this->pump.status(), Status::SERVICE_MODE);
  // The contactor is welded: the pump is still running while someone has the filter open
  this->run(5);
  EXPECT_EQ(this->pump.status(), Status::WARNING_RELAY_MISMATCH);
  EXPECT_EQ(this->pump.problem(), Problem::RELAY_MISMATCH);
}

TEST_F(FeedbackTest, AnotherProblemIsShownAheadOfTheMismatch) {
  this->pump.set_has_flow_sensor(true);
  this->pump.set_flow(Signal::OFF);
  this->pump.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->tick();
  this->run(10);
  EXPECT_EQ(this->pump.status(), Status::WARNING_RELAY_MISMATCH);
  // Past the prime timeout the missing flow is the more useful thing to say
  this->run(30);
  EXPECT_EQ(this->pump.problem(), Problem::NO_FLOW);
  EXPECT_EQ(this->pump.status(), Status::WARNING_NO_FLOW);
  EXPECT_TRUE(this->pump.relay_mismatch());
}

TEST_F(FeedbackTest, HeaterWarnsWhenItsRelayDidNotClose) {
  this->heater.set_feedback(Signal::OFF);
  this->pump.set_mode(PumpMode::ON);
  this->heater.set_heat(true);
  this->tick();
  this->run(60);
  ASSERT_TRUE(this->heater.relay());
  this->run(4);
  EXPECT_FALSE(this->heater.has_problem());
  this->run(1);
  EXPECT_EQ(this->heater.problem(), Problem::RELAY_MISMATCH);
  EXPECT_EQ(this->heater.status(), Status::WARNING_RELAY_MISMATCH);
  EXPECT_TRUE(this->heater.relay());
  EXPECT_FALSE(this->heater.has_fault());
}

TEST_F(FeedbackTest, HeaterWarnsWhenItsRelayDidNotOpen) {
  this->heater.set_feedback(Signal::ON);
  this->tick();
  this->run(5);
  EXPECT_EQ(this->heater.problem(), Problem::RELAY_MISMATCH);
  EXPECT_EQ(this->heater.status(), Status::WARNING_RELAY_MISMATCH);
  this->heater.set_feedback(Signal::OFF);
  this->run(1);
  EXPECT_FALSE(this->heater.has_problem());
  EXPECT_EQ(this->heater.status(), Status::OFF);
}

TEST_F(FeedbackTest, HeaterFaultIsShownAheadOfTheMismatch) {
  this->heater.set_feedback(Signal::ON);
  this->heater.restore_fault(Problem::HIGH_RETURN_TEMPERATURE);
  this->tick();
  this->run(10);
  EXPECT_TRUE(this->heater.relay_mismatch());
  EXPECT_EQ(this->heater.problem(), Problem::HIGH_RETURN_TEMPERATURE);
  EXPECT_EQ(this->heater.status(), Status::FAULT_HIGH_RETURN_TEMPERATURE);
}

}  // namespace esphome::pool_control::testing
