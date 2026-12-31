#include "bed_core.h"

#include <gtest/gtest.h>

namespace esphome::bed_sensor::testing {

// Raw ADC readings: 1024 is no pressure, 0 is full pressure. A side is occupied above 75 %
// (a reading below 256) and counts toward "someone in the middle" above 40 % (below 614.4).
static constexpr float EMPTY = 1024.0f;
static constexpr float OCCUPIED = 100.0f;
static constexpr float MIDDLE = 500.0f;

// ── Pressure percentage ──────────────────────────────────────────────────────

TEST(BedCorePercent, EmptyIsZero) { EXPECT_FLOAT_EQ(pressure_percent(1024.0f), 0.0f); }

TEST(BedCorePercent, FullPressureIsOneHundred) { EXPECT_FLOAT_EQ(pressure_percent(0.0f), 100.0f); }

TEST(BedCorePercent, IsLinear) {
  EXPECT_FLOAT_EQ(pressure_percent(512.0f), 50.0f);
  EXPECT_FLOAT_EQ(pressure_percent(256.0f), 75.0f);
}

TEST(BedCorePercent, AboveEmptyIsNegative) { EXPECT_LT(pressure_percent(1100.0f), 0.0f); }

TEST(BedCoreEvaluate, ReportsBothPercentages) {
  const Occupancy result = evaluate(512.0f, 256.0f);
  EXPECT_FLOAT_EQ(result.side_one_percent, 50.0f);
  EXPECT_FLOAT_EQ(result.side_two_percent, 75.0f);
}

// ── Occupancy ────────────────────────────────────────────────────────────────

TEST(BedCoreEvaluate, EmptyBed) {
  const Occupancy result = evaluate(EMPTY, EMPTY);
  EXPECT_FALSE(result.side_one);
  EXPECT_FALSE(result.side_two);
  EXPECT_FALSE(result.someone);
  EXPECT_EQ(result.count, 0);
  EXPECT_EQ(result.status, Status::EMPTY);
}

TEST(BedCoreEvaluate, SideOneOnly) {
  const Occupancy result = evaluate(OCCUPIED, EMPTY);
  EXPECT_TRUE(result.side_one);
  EXPECT_FALSE(result.side_two);
  EXPECT_FALSE(result.someone);
  EXPECT_EQ(result.count, 1);
  EXPECT_EQ(result.status, Status::SIDE_ONE);
}

TEST(BedCoreEvaluate, SideTwoOnly) {
  const Occupancy result = evaluate(EMPTY, OCCUPIED);
  EXPECT_FALSE(result.side_one);
  EXPECT_TRUE(result.side_two);
  EXPECT_FALSE(result.someone);
  EXPECT_EQ(result.count, 1);
  EXPECT_EQ(result.status, Status::SIDE_TWO);
}

TEST(BedCoreEvaluate, BothSides) {
  const Occupancy result = evaluate(OCCUPIED, OCCUPIED);
  EXPECT_TRUE(result.side_one);
  EXPECT_TRUE(result.side_two);
  EXPECT_FALSE(result.someone);
  EXPECT_EQ(result.count, 2);
  EXPECT_EQ(result.status, Status::BOTH);
}

TEST(BedCoreEvaluate, SomeoneInTheMiddle) {
  const Occupancy result = evaluate(MIDDLE, MIDDLE);
  EXPECT_FALSE(result.side_one);
  EXPECT_FALSE(result.side_two);
  EXPECT_TRUE(result.someone);
  EXPECT_EQ(result.count, 1);
  EXPECT_EQ(result.status, Status::SOMEONE);
}

TEST(BedCoreEvaluate, MiddlePressureOnOneSideOnlyIsEmpty) {
  EXPECT_EQ(evaluate(MIDDLE, EMPTY).status, Status::EMPTY);
  EXPECT_EQ(evaluate(EMPTY, MIDDLE).status, Status::EMPTY);
}

TEST(BedCoreEvaluate, SideOccupiedWithMiddlePressureOnTheOtherIsNotSomeone) {
  // "Someone" is only for a person in the middle, never in addition to a side
  const Occupancy result = evaluate(OCCUPIED, MIDDLE);
  EXPECT_TRUE(result.side_one);
  EXPECT_FALSE(result.side_two);
  EXPECT_FALSE(result.someone);
  EXPECT_EQ(result.count, 1);
  EXPECT_EQ(result.status, Status::SIDE_ONE);

  EXPECT_EQ(evaluate(MIDDLE, OCCUPIED).status, Status::SIDE_TWO);
}

TEST(BedCoreEvaluate, CountNeverExceedsTwo) {
  for (float one = 0.0f; one <= 1024.0f; one += 16.0f) {
    for (float two = 0.0f; two <= 1024.0f; two += 16.0f) {
      const Occupancy result = evaluate(one, two);
      EXPECT_LE(result.count, 2) << one << ", " << two;
      EXPECT_FALSE(result.someone && (result.side_one || result.side_two)) << one << ", " << two;
    }
  }
}

// ── Thresholds ───────────────────────────────────────────────────────────────

TEST(BedCoreThresholds, SideNeedsMoreThanSeventyFivePercent) {
  // 256 is exactly 75 %, which is not enough
  EXPECT_FALSE(evaluate(256.0f, EMPTY).side_one);
  EXPECT_TRUE(evaluate(255.0f, EMPTY).side_one);
  EXPECT_FALSE(evaluate(EMPTY, 256.0f).side_two);
  EXPECT_TRUE(evaluate(EMPTY, 255.0f).side_two);
}

TEST(BedCoreThresholds, SomeoneNeedsMoreThanFortyPercentOnBothSides) {
  // 614.4 is exactly 40 %
  EXPECT_FALSE(evaluate(614.4f, MIDDLE).someone);
  EXPECT_FALSE(evaluate(MIDDLE, 614.4f).someone);
  EXPECT_TRUE(evaluate(614.0f, 614.0f).someone);
  EXPECT_FALSE(evaluate(615.0f, 615.0f).someone);
}

TEST(BedCoreThresholds, SomeoneUpToTheSideThreshold) {
  EXPECT_TRUE(evaluate(256.0f, 256.0f).someone);
  EXPECT_FALSE(evaluate(255.0f, 256.0f).someone);
}

// ── Holding through brief dropouts ───────────────────────────────────────────

TEST(BedCoreHold, DefaultPassesReadingsThrough) {
  PressureHold hold;
  EXPECT_FLOAT_EQ(hold.add(OCCUPIED), OCCUPIED);
  EXPECT_FLOAT_EQ(hold.add(EMPTY), EMPTY);
  EXPECT_FLOAT_EQ(hold.add(OCCUPIED), OCCUPIED);
}

TEST(BedCoreHold, FirstReadingIsUsedAtOnce) {
  PressureHold hold;
  hold.set_size(3);
  EXPECT_FLOAT_EQ(hold.add(EMPTY), EMPTY);
}

TEST(BedCoreHold, OccupiedIsNotDelayed) {
  PressureHold hold;
  hold.set_size(3);
  for (int i = 0; i < 5; i++) {
    hold.add(EMPTY);
  }
  EXPECT_FLOAT_EQ(hold.add(OCCUPIED), OCCUPIED);
}

TEST(BedCoreHold, IgnoresFewerVacantReadingsThanTheSize) {
  PressureHold hold;
  hold.set_size(3);
  for (int i = 0; i < 4; i++) {
    EXPECT_TRUE(evaluate(hold.add(OCCUPIED), EMPTY).side_one);
    EXPECT_TRUE(evaluate(hold.add(EMPTY), EMPTY).side_one);
    EXPECT_TRUE(evaluate(hold.add(EMPTY), EMPTY).side_one);
  }
}

TEST(BedCoreHold, VacantOnTheLastRequiredReading) {
  PressureHold hold;
  hold.set_size(3);
  hold.add(OCCUPIED);
  EXPECT_TRUE(evaluate(hold.add(EMPTY), EMPTY).side_one);
  EXPECT_TRUE(evaluate(hold.add(EMPTY), EMPTY).side_one);
  EXPECT_FALSE(evaluate(hold.add(EMPTY), EMPTY).side_one);
}

TEST(BedCoreHold, HoldsSomeoneInTheMiddle) {
  PressureHold one;
  PressureHold two;
  one.set_size(2);
  two.set_size(2);
  one.add(MIDDLE);
  two.add(MIDDLE);
  EXPECT_TRUE(evaluate(one.add(EMPTY), two.add(MIDDLE)).someone);
  EXPECT_FALSE(evaluate(one.add(EMPTY), two.add(MIDDLE)).someone);
}

TEST(BedCoreHold, SizeIsKeptInRange) {
  PressureHold hold;
  hold.set_size(0);
  hold.add(OCCUPIED);
  EXPECT_FLOAT_EQ(hold.add(EMPTY), EMPTY);

  hold.set_size(MAX_VACANT_READINGS + 5);
  hold.add(OCCUPIED);
  for (int i = 1; i < MAX_VACANT_READINGS; i++) {
    EXPECT_FLOAT_EQ(hold.add(EMPTY), OCCUPIED) << i;
  }
  EXPECT_FLOAT_EQ(hold.add(EMPTY), EMPTY);
}

}  // namespace esphome::bed_sensor::testing
