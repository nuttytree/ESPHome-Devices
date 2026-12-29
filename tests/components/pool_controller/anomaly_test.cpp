#include "pump_core.h"

#include <cmath>
#include <cstring>

#include <gtest/gtest.h>

namespace esphome::pool_controller::testing {

static constexpr float THRESHOLD_PCT = 10.0f;  // band 0.2 A and clear band 0.1 A around 2 A

/// A locked baseline at 2 A with a learned standard deviation of 0.1 A.
static AnomalyBaseline locked_baseline() {
  AnomalyBaseline baseline;
  baseline.steady_state = 2.0f;
  baseline.drift_ema = 2.0f;
  baseline.sample_count = 200;
  baseline.var_mean = 2.0f;
  baseline.var_m2 = 0.01f * 199.0f;
  return baseline;
}

static bool is(const char *reason, const char *expected) {
  return reason != nullptr && std::strcmp(reason, expected) == 0;
}

class Monitor : public ::testing::Test {
 protected:
  MonitorVerdict sample(float current, bool detected = false) {
    return monitor_sample(this->baseline, this->spread, this->streak, detected, THRESHOLD_PCT, current);
  }

  AnomalyBaseline baseline{locked_baseline()};
  float spread{0.0f};
  uint8_t streak{0};
};

// ── Learning ──────────────────────────────────────────────────────────────────

TEST(Learn, FirstSampleSeedsEverything) {
  AnomalyBaseline baseline;
  learn_sample(baseline, 0, 3.0f);
  EXPECT_FLOAT_EQ(baseline.steady_state, 3.0f);
  EXPECT_FLOAT_EQ(baseline.drift_ema, 3.0f);
  EXPECT_FLOAT_EQ(baseline.var_mean, 3.0f);
  EXPECT_FLOAT_EQ(baseline.var_m2, 0.0f);
  // The count is the caller's
  EXPECT_EQ(baseline.sample_count, 0u);
}

TEST(Learn, SteadyStateIsAnExponentialAverage) {
  AnomalyBaseline baseline;
  learn_sample(baseline, 0, 1.0f);
  learn_sample(baseline, 1, 2.0f);
  EXPECT_FLOAT_EQ(baseline.steady_state, 1.1f);
  EXPECT_FLOAT_EQ(baseline.drift_ema, 1.1f);
}

TEST(Learn, VarianceIsWelford) {
  AnomalyBaseline baseline;
  learn_sample(baseline, 0, 1.0f);
  learn_sample(baseline, 1, 2.0f);
  learn_sample(baseline, 2, 3.0f);
  EXPECT_FLOAT_EQ(baseline.var_mean, 2.0f);
  // Sample variance of 1, 2, 3 is 1, so m2 = 1 * (n - 1)
  EXPECT_FLOAT_EQ(baseline.var_m2, 2.0f);
}

// ── Monitoring ────────────────────────────────────────────────────────────────

TEST_F(Monitor, InSpecSampleClears) {
  const MonitorVerdict verdict = this->sample(2.05f, true);
  EXPECT_EQ(verdict.reason, nullptr);
  EXPECT_TRUE(verdict.clear);
}

TEST_F(Monitor, BetweenClearAndTripBandsNeitherTripsNorClears) {
  const MonitorVerdict verdict = this->sample(2.15f, true);
  EXPECT_EQ(verdict.reason, nullptr);
  EXPECT_FALSE(verdict.clear);
}

TEST_F(Monitor, HighCurrentTripsOnTheThirdSampleInARow) {
  EXPECT_EQ(this->sample(2.5f).reason, nullptr);
  EXPECT_EQ(this->sample(2.5f).reason, nullptr);
  const MonitorVerdict verdict = this->sample(2.5f);
  EXPECT_TRUE(is(verdict.reason, "CURRENT_HIGH"));
  EXPECT_FALSE(verdict.clear);
}

TEST_F(Monitor, LowCurrentTrips) {
  this->sample(1.5f);
  this->sample(1.5f);
  EXPECT_TRUE(is(this->sample(1.5f).reason, "CURRENT_LOW"));
}

TEST_F(Monitor, InBandSampleResetsTheStreak) {
  this->sample(2.5f);
  this->sample(2.5f);
  this->sample(2.0f);
  EXPECT_EQ(this->streak, 0);
  EXPECT_EQ(this->sample(2.5f).reason, nullptr);
  EXPECT_EQ(this->sample(2.5f).reason, nullptr);
}

TEST_F(Monitor, NothingFiresWhileAlreadyDetected) {
  this->sample(2.5f, true);
  this->sample(2.5f, true);
  EXPECT_EQ(this->sample(2.5f, true).reason, nullptr);
}

TEST_F(Monitor, StreakSaturates) {
  this->streak = 0xFF;
  this->sample(2.5f, true);
  EXPECT_EQ(this->streak, 0xFF);
}

TEST_F(Monitor, DriftTrips) {
  // The slow EMA has wandered more than half the trip band (0.1 A) away
  this->baseline.drift_ema = 2.3f;
  const MonitorVerdict verdict = this->sample(2.0f);
  EXPECT_TRUE(is(verdict.reason, "BASELINE_DRIFT"));
  EXPECT_FALSE(verdict.clear);
}

TEST_F(Monitor, DriftEmaMovesSlowly) {
  this->sample(3.0f);
  EXPECT_NEAR(this->baseline.drift_ema, 2.001f, 1e-5f);
}

TEST_F(Monitor, VarianceSpikeTrips) {
  // Live spread is far beyond four learned standard deviations (0.4 A)
  this->spread = 1.0f;
  const MonitorVerdict verdict = this->sample(2.05f);
  EXPECT_TRUE(is(verdict.reason, "VARIANCE_SPIKE"));
  EXPECT_FALSE(verdict.clear);
}

TEST_F(Monitor, NoVarianceCheckWithoutALearnedSpread) {
  this->baseline.sample_count = 1;
  this->spread = 1.0f;
  const MonitorVerdict verdict = this->sample(2.05f);
  EXPECT_EQ(verdict.reason, nullptr);
  EXPECT_TRUE(verdict.clear);
}

TEST_F(Monitor, CurrentDeviationTakesPriority) {
  this->baseline.drift_ema = 2.3f;
  this->spread = 1.0f;
  this->streak = 2;
  EXPECT_TRUE(is(this->sample(2.5f).reason, "CURRENT_HIGH"));
}

TEST_F(Monitor, ZeroBaselineOnlyUpdatesDrift) {
  this->baseline.steady_state = 0.0f;
  this->spread = 0.5f;
  const MonitorVerdict verdict = this->sample(5.0f, true);
  EXPECT_EQ(verdict.reason, nullptr);
  EXPECT_FALSE(verdict.clear);
  EXPECT_FLOAT_EQ(this->spread, 0.5f);
  EXPECT_GT(this->baseline.drift_ema, 2.0f);
}

// ── Startup peak ──────────────────────────────────────────────────────────────

TEST(StartupPeak, FirstRunSeedsTheReference) {
  AnomalyBaseline baseline;
  EXPECT_FALSE(fold_startup_peak(baseline, 10.0f, false));
  EXPECT_FLOAT_EQ(baseline.startup_peak, 10.0f);
  EXPECT_EQ(baseline.startup_runs, 1);
}

TEST(StartupPeak, AveragesRuns) {
  AnomalyBaseline baseline;
  fold_startup_peak(baseline, 10.0f, false);
  fold_startup_peak(baseline, 12.0f, false);
  EXPECT_FLOAT_EQ(baseline.startup_peak, 11.0f);
  EXPECT_EQ(baseline.startup_runs, 2);
}

TEST(StartupPeak, LowPeakNeedsThreeRunsOfHistory) {
  AnomalyBaseline baseline;
  fold_startup_peak(baseline, 10.0f, false);
  fold_startup_peak(baseline, 10.0f, false);
  EXPECT_FALSE(fold_startup_peak(baseline, 1.0f, false));
}

TEST(StartupPeak, LowPeakIsReportedAgainstThePreviousReference) {
  AnomalyBaseline baseline;
  for (int i = 0; i < 3; i++)
    fold_startup_peak(baseline, 10.0f, false);
  EXPECT_TRUE(fold_startup_peak(baseline, 4.0f, false));
  // Still folded in afterwards
  EXPECT_FLOAT_EQ(baseline.startup_peak, 8.5f);
  EXPECT_EQ(baseline.startup_runs, 4);
}

TEST(StartupPeak, HalfTheReferenceIsNotLow) {
  AnomalyBaseline baseline;
  for (int i = 0; i < 3; i++)
    fold_startup_peak(baseline, 10.0f, false);
  EXPECT_FALSE(fold_startup_peak(baseline, 5.0f, false));
}

TEST(StartupPeak, NotReportedWhileAlreadyDetected) {
  AnomalyBaseline baseline;
  for (int i = 0; i < 3; i++)
    fold_startup_peak(baseline, 10.0f, false);
  EXPECT_FALSE(fold_startup_peak(baseline, 1.0f, true));
}

TEST(StartupPeak, ReferenceFreezesAfterTenRuns) {
  AnomalyBaseline baseline;
  for (int i = 0; i < 10; i++)
    fold_startup_peak(baseline, 10.0f, false);
  EXPECT_EQ(baseline.startup_runs, 10);
  fold_startup_peak(baseline, 20.0f, false);
  EXPECT_FLOAT_EQ(baseline.startup_peak, 10.0f);
  EXPECT_EQ(baseline.startup_runs, 10);
}

}  // namespace esphome::pool_controller::testing
