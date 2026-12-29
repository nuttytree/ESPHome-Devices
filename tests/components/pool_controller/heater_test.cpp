#include "pump_core.h"

#include <cmath>

#include <gtest/gtest.h>

namespace esphome::pool_controller::testing {

static constexpr float TARGET = 26.0f;
static constexpr float DEADBAND = 0.5f;
static constexpr float OVERRUN = 0.25f;

TEST(Heater, IdleHeaterStartsAtTargetMinusDeadband) {
  EXPECT_FALSE(heater_should_heat(false, 25.6f, TARGET, DEADBAND, OVERRUN));
  EXPECT_TRUE(heater_should_heat(false, 25.5f, TARGET, DEADBAND, OVERRUN));
  EXPECT_TRUE(heater_should_heat(false, 20.0f, TARGET, DEADBAND, OVERRUN));
}

TEST(Heater, RunningHeaterStopsAtTargetPlusOverrun) {
  EXPECT_TRUE(heater_should_heat(true, 26.0f, TARGET, DEADBAND, OVERRUN));
  EXPECT_TRUE(heater_should_heat(true, 26.2f, TARGET, DEADBAND, OVERRUN));
  EXPECT_FALSE(heater_should_heat(true, 26.25f, TARGET, DEADBAND, OVERRUN));
  EXPECT_FALSE(heater_should_heat(true, 30.0f, TARGET, DEADBAND, OVERRUN));
}

TEST(Heater, HoldsStateInsideTheBand) {
  EXPECT_FALSE(heater_should_heat(false, 26.0f, TARGET, DEADBAND, OVERRUN));
  EXPECT_TRUE(heater_should_heat(true, 25.8f, TARGET, DEADBAND, OVERRUN));
}

TEST(Heater, UnknownTargetLeavesTheHeaterAsItIs) {
  EXPECT_FALSE(heater_should_heat(false, 20.0f, NAN, DEADBAND, OVERRUN));
  EXPECT_TRUE(heater_should_heat(true, 30.0f, NAN, DEADBAND, OVERRUN));
}

TEST(Heater, ConvertsFahrenheit) {
  EXPECT_FLOAT_EQ(to_celsius(212.0f, true), 100.0f);
  EXPECT_FLOAT_EQ(to_celsius(32.0f, true), 0.0f);
  EXPECT_FLOAT_EQ(to_celsius(25.0f, false), 25.0f);
}

}  // namespace esphome::pool_controller::testing
