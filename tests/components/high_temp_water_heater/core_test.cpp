#include <cmath>
#include <limits>

#include <gtest/gtest.h>

#include "high_temp_core.h"

namespace esphome::high_temp_water_heater::testing {

static constexpr float NaN = std::numeric_limits<float>::quiet_NaN();

// ── floats_equal ──────────────────────────────────────────────────────────────

TEST(FloatsEqual, NanHandling) {
  EXPECT_TRUE(floats_equal(NaN, NaN));
  EXPECT_FALSE(floats_equal(NaN, 50.0f));
  EXPECT_FALSE(floats_equal(50.0f, NaN));
}

TEST(FloatsEqual, ToleratesLessThanATenth) {
  EXPECT_TRUE(floats_equal(50.0f, 50.0f));
  EXPECT_TRUE(floats_equal(50.0f, 50.09f));
  EXPECT_TRUE(floats_equal(50.09f, 50.0f));
  EXPECT_FALSE(floats_equal(50.0f, 50.15f));
  EXPECT_FALSE(floats_equal(50.15f, 50.0f));
}

// ── monitored_temperature ─────────────────────────────────────────────────────

TEST(MonitoredTemperature, CelsiusPassesThroughWithOffset) {
  EXPECT_FLOAT_EQ(monitored_temperature(50.0f, false, 0.0f), 50.0f);
  EXPECT_FLOAT_EQ(monitored_temperature(50.0f, false, 5.5f), 55.5f);
}

TEST(MonitoredTemperature, FahrenheitIsConverted) {
  EXPECT_NEAR(monitored_temperature(212.0f, true, 0.0f), 100.0f, 1e-4f);
  EXPECT_NEAR(monitored_temperature(32.0f, true, 0.0f), 0.0f, 1e-4f);
  // The offset is already in °C (codegen converts "10 °F" to 5.5556)
  EXPECT_NEAR(monitored_temperature(140.0f, true, 10.0f / 1.8f), 60.0f + 10.0f / 1.8f, 1e-4f);
}

TEST(MonitoredTemperature, NanStaysNan) {
  EXPECT_TRUE(std::isnan(monitored_temperature(NaN, false, 5.0f)));
  EXPECT_TRUE(std::isnan(monitored_temperature(NaN, true, 5.0f)));
}

// ── decide ────────────────────────────────────────────────────────────────────

// Target 60 °C with the source regulating at 50 °C, so bang-bang is in use: heat on at or
// below 57, off at or above 61.
class DecideTest : public ::testing::Test {
 protected:
  ControlInputs in{
      .off = false, .target = 60.0f, .source_target = 50.0f, .monitored = 55.0f, .dead_band = 3.0f, .over_run = 1.0f};
  bool heating{false};

  ControlState at(float monitored) {
    this->in.monitored = monitored;
    return decide(this->in, this->heating);
  }
};

TEST_F(DecideTest, WaitsForMonitoredTemperature) {
  this->heating = true;
  EXPECT_EQ(this->at(NaN), ControlState::WAITING);
  // The latch is left as it was
  EXPECT_TRUE(this->heating);
}

TEST_F(DecideTest, WaitsForTargetTemperature) {
  this->in.target = NaN;
  EXPECT_EQ(this->at(20.0f), ControlState::WAITING);
  EXPECT_FALSE(this->heating);
}

TEST_F(DecideTest, WaitingTakesPrecedenceOverOff) {
  this->in.off = true;
  EXPECT_EQ(this->at(NaN), ControlState::WAITING);
}

TEST_F(DecideTest, OffClearsTheLatch) {
  this->in.off = true;
  this->heating = true;
  EXPECT_EQ(this->at(20.0f), ControlState::OFF);
  EXPECT_FALSE(this->heating);
}

TEST_F(DecideTest, MatchingTargetsMirror) {
  this->in.source_target = 60.05f;
  this->heating = true;
  EXPECT_EQ(this->at(20.0f), ControlState::MIRROR);
  EXPECT_FALSE(this->heating);
  // Even when hot
  EXPECT_EQ(this->at(90.0f), ControlState::MIRROR);
}

TEST_F(DecideTest, OffTakesPrecedenceOverMirror) {
  this->in.source_target = 60.0f;
  this->in.off = true;
  EXPECT_EQ(this->at(20.0f), ControlState::OFF);
}

TEST_F(DecideTest, StartsAtTargetMinusDeadBand) {
  EXPECT_EQ(this->at(57.5f), ControlState::IDLE);
  EXPECT_FALSE(this->heating);
  EXPECT_EQ(this->at(57.0f), ControlState::HEATING);
  EXPECT_TRUE(this->heating);
}

TEST_F(DecideTest, StopsAtTargetPlusOverRun) {
  this->heating = true;
  EXPECT_EQ(this->at(60.5f), ControlState::HEATING);
  EXPECT_EQ(this->at(61.0f), ControlState::IDLE);
  EXPECT_FALSE(this->heating);
}

TEST_F(DecideTest, HysteresisCycle) {
  // Cooling from above: stays idle through the band
  for (float t : {62.0f, 60.0f, 58.0f, 57.1f})
    EXPECT_EQ(this->at(t), ControlState::IDLE) << t;
  EXPECT_EQ(this->at(56.0f), ControlState::HEATING);
  // Warming back up: keeps heating through the band and past the target
  for (float t : {57.5f, 59.0f, 60.0f, 60.9f})
    EXPECT_EQ(this->at(t), ControlState::HEATING) << t;
  EXPECT_EQ(this->at(61.2f), ControlState::IDLE);
  EXPECT_EQ(this->at(59.0f), ControlState::IDLE);
}

TEST_F(DecideTest, ZeroOverRunStopsAtTarget) {
  this->in.over_run = 0.0f;
  this->heating = true;
  EXPECT_EQ(this->at(59.9f), ControlState::HEATING);
  EXPECT_EQ(this->at(60.0f), ControlState::IDLE);
}

TEST_F(DecideTest, ZeroDeadBandStartsAtTarget) {
  this->in.dead_band = 0.0f;
  EXPECT_EQ(this->at(60.1f), ControlState::IDLE);
  EXPECT_EQ(this->at(60.0f), ControlState::HEATING);
}

TEST_F(DecideTest, TurningOffThenOnStartsFromIdle) {
  EXPECT_EQ(this->at(56.0f), ControlState::HEATING);
  this->in.off = true;
  EXPECT_EQ(this->at(59.0f), ControlState::OFF);
  this->in.off = false;
  // Inside the band, so a fresh start waits for the dead band again
  EXPECT_EQ(this->at(59.0f), ControlState::IDLE);
}

TEST_F(DecideTest, TargetBelowSourceTargetStillUsesBangBang) {
  this->in.target = 45.0f;
  this->in.source_target = 50.0f;
  EXPECT_EQ(this->at(43.0f), ControlState::IDLE);
  EXPECT_EQ(this->at(42.0f), ControlState::HEATING);
  EXPECT_EQ(this->at(46.0f), ControlState::IDLE);
}

// The water-heater device: 10 °F sensor offset, 5 °F dead band, no over run.
TEST_F(DecideTest, WaterHeaterDeviceSettings) {
  const float offset = 10.0f / 1.8f;
  this->in.target = (140.0f - 32.0f) / 1.8f;  // 140 °F
  this->in.dead_band = 5.0f / 1.8f;
  this->in.over_run = 0.0f;
  // The lower tank reads 126 °F: + 10 °F offset is 136 °F, inside the dead band
  EXPECT_EQ(this->at(monitored_temperature(126.0f, true, offset)), ControlState::IDLE);
  // 124 °F + 10 is 134 °F, at or below 135 °F: heat
  EXPECT_EQ(this->at(monitored_temperature(124.0f, true, offset)), ControlState::HEATING);
  EXPECT_EQ(this->at(monitored_temperature(129.0f, true, offset)), ControlState::HEATING);
  // 130 °F + 10 reaches the 140 °F target: stop
  EXPECT_EQ(this->at(monitored_temperature(130.5f, true, offset)), ControlState::IDLE);
}

TEST(SourceFollowsMode, OnlyMirrorAndHeating) {
  EXPECT_TRUE(source_follows_mode(ControlState::MIRROR));
  EXPECT_TRUE(source_follows_mode(ControlState::HEATING));
  EXPECT_FALSE(source_follows_mode(ControlState::OFF));
  EXPECT_FALSE(source_follows_mode(ControlState::IDLE));
  EXPECT_FALSE(source_follows_mode(ControlState::WAITING));
}

}  // namespace esphome::high_temp_water_heater::testing
