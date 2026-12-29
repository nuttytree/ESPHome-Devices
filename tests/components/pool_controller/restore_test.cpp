#include "pump_core.h"

#include <gtest/gtest.h>

namespace esphome::pool_controller::testing {

// The start of an hour slot, and a time half way through it
static constexpr uint32_t SLOT_START = 1'800'000'000u;
static constexpr uint32_t MID_SLOT = SLOT_START + 1800u;
static constexpr uint32_t MAX_AGE = 600u;

static PumpRunState saved(uint32_t at, uint32_t runtime, uint32_t off_since) {
  PumpRunState state;
  state.saved_utc = at;
  state.slot_hour = at / SLOT_SECONDS;
  state.runtime_seconds = runtime;
  state.off_since_utc = off_since;
  return state;
}

TEST(MakeRunState, RunningPumpHasNoStopTime) {
  uint32_t last_off = 0;
  const PumpRunState state = make_run_state(MID_SLOT, 700, true, last_off);
  EXPECT_EQ(state.saved_utc, MID_SLOT);
  EXPECT_EQ(state.slot_hour, SLOT_START / SLOT_SECONDS);
  EXPECT_EQ(state.runtime_seconds, 700u);
  EXPECT_EQ(state.off_since_utc, 0u);
  EXPECT_EQ(last_off, 0u);
}

TEST(MakeRunState, StoppedPumpKeepsItsStopTime) {
  uint32_t last_off = MID_SLOT - 100;
  const PumpRunState state = make_run_state(MID_SLOT, 700, false, last_off);
  EXPECT_EQ(state.off_since_utc, MID_SLOT - 100);
  EXPECT_EQ(last_off, MID_SLOT - 100);
}

TEST(MakeRunState, StoppedPumpWithoutStopTimeIsStampedNow) {
  // Leaving 0 would read as "was running" on restore and skip the minimum off-time
  uint32_t last_off = 0;
  const PumpRunState state = make_run_state(MID_SLOT, 0, false, last_off);
  EXPECT_EQ(state.off_since_utc, MID_SLOT);
  EXPECT_EQ(last_off, MID_SLOT);
}

TEST(PlanRestore, NothingSaved) {
  EXPECT_EQ(plan_restore(PumpRunState{}, MID_SLOT, MAX_AGE).outcome, RestoreOutcome::NO_STATE);
}

TEST(PlanRestore, SnapshotFromTheFutureIsIgnored) {
  const RestorePlan plan = plan_restore(saved(MID_SLOT + 1, 100, 0), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::FUTURE);
}

TEST(PlanRestore, SnapshotOlderThanTheLimitIsDiscarded) {
  const RestorePlan plan = plan_restore(saved(MID_SLOT - MAX_AGE - 1, 100, 0), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::TOO_OLD);
  EXPECT_EQ(plan.age_s, MAX_AGE + 1);
}

TEST(PlanRestore, SnapshotExactlyAtTheLimitIsResumed) {
  const RestorePlan plan = plan_restore(saved(MID_SLOT - MAX_AGE, 100, 0), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::RESUMED);
  EXPECT_EQ(plan.age_s, MAX_AGE);
}

TEST(PlanRestore, RunningPumpResumesInTheSameSlotWithNoOffTime) {
  const RestorePlan plan = plan_restore(saved(MID_SLOT - 60, 900, 0), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::RESUMED);
  EXPECT_TRUE(plan.same_slot);
  EXPECT_EQ(plan.runtime_seconds, 900u);
  EXPECT_EQ(plan.last_off_utc, 0u);
  EXPECT_EQ(plan.remaining_off_ms, 0u);
}

TEST(PlanRestore, RuntimeIsDroppedWhenTheSlotChangedDuringTheOutage) {
  const RestorePlan plan = plan_restore(saved(SLOT_START - 60, 900, 0), SLOT_START + 60, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::RESUMED);
  EXPECT_FALSE(plan.same_slot);
  EXPECT_EQ(plan.runtime_seconds, 0u);
}

TEST(PlanRestore, StoppedPumpServesTheRestOfItsOffTime) {
  const RestorePlan plan = plan_restore(saved(MID_SLOT - 30, 900, MID_SLOT - 60), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.last_off_utc, MID_SLOT - 60);
  EXPECT_EQ(plan.remaining_off_ms, MIN_OFF_TIME_MS - 60'000u);
}

TEST(PlanRestore, StoppedPumpThatServedItsOffTimeMayStart) {
  const uint32_t off_for = MIN_OFF_TIME_MS / 1000;
  const RestorePlan plan = plan_restore(saved(MID_SLOT - 30, 900, MID_SLOT - off_for), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.remaining_off_ms, 0u);
}

TEST(PlanRestore, StopTimeAfterNowServesTheFullOffTime) {
  const RestorePlan plan = plan_restore(saved(MID_SLOT, 900, MID_SLOT + 5), MID_SLOT, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::RESUMED);
  EXPECT_EQ(plan.remaining_off_ms, MIN_OFF_TIME_MS);
}

TEST(PlanRestore, RoundTrip) {
  uint32_t last_off = 0;
  const PumpRunState state = make_run_state(MID_SLOT, 1200, false, last_off);
  const RestorePlan plan = plan_restore(state, MID_SLOT + 120, MAX_AGE);
  EXPECT_EQ(plan.outcome, RestoreOutcome::RESUMED);
  EXPECT_EQ(plan.runtime_seconds, 1200u);
  EXPECT_EQ(plan.last_off_utc, MID_SLOT);
  EXPECT_EQ(plan.remaining_off_ms, MIN_OFF_TIME_MS - 120'000u);
}

}  // namespace esphome::pool_controller::testing
