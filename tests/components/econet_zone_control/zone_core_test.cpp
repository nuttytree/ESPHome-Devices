#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "zone_core.h"

namespace esphome::econet_zone_control::testing {

static constexpr uint64_t MINUTE = 60ull * 1000ull;

// ── Unit conversion ──────────────────────────────────────────────────────────

TEST(Conversion, FahrenheitToCelsius) {
  EXPECT_FLOAT_EQ(fahrenheit_to_celsius(32.0f), 0.0f);
  EXPECT_FLOAT_EQ(fahrenheit_to_celsius(212.0f), 100.0f);
  EXPECT_FLOAT_EQ(fahrenheit_to_celsius(-40.0f), -40.0f);
  EXPECT_NEAR(fahrenheit_to_celsius(70.0f), 21.111f, 0.001f);
}

TEST(Conversion, CelsiusToFahrenheit) {
  EXPECT_FLOAT_EQ(celsius_to_fahrenheit(0.0f), 32.0f);
  EXPECT_FLOAT_EQ(celsius_to_fahrenheit(100.0f), 212.0f);
  EXPECT_FLOAT_EQ(celsius_to_fahrenheit(-40.0f), -40.0f);
}

TEST(Conversion, RoundTrip) {
  for (float f = 50.0f; f <= 90.0f; f += 0.5f)
    EXPECT_NEAR(celsius_to_fahrenheit(fahrenheit_to_celsius(f)), f, 0.001f);
}

TEST(Conversion, NanStaysNan) { EXPECT_TRUE(std::isnan(fahrenheit_to_celsius(NAN))); }

// ── Operating mode classification ───────────────────────────────────────────

TEST(OperatingMode, Keywords) {
  EXPECT_EQ(action_from_operating_mode("Heat"), OperatingAction::HEATING);
  EXPECT_EQ(action_from_operating_mode("Gas Heat"), OperatingAction::HEATING);
  EXPECT_EQ(action_from_operating_mode("Cool"), OperatingAction::COOLING);
  EXPECT_EQ(action_from_operating_mode("Cooling Stage 2"), OperatingAction::COOLING);
  EXPECT_EQ(action_from_operating_mode("Fan Only"), OperatingAction::FAN);
}

TEST(OperatingMode, OffWinsOverOtherKeywords) {
  EXPECT_EQ(action_from_operating_mode("Off"), OperatingAction::IDLE);
  EXPECT_EQ(action_from_operating_mode("Heat Off"), OperatingAction::IDLE);
  EXPECT_EQ(action_from_operating_mode("Cool Off"), OperatingAction::IDLE);
  EXPECT_EQ(action_from_operating_mode("Fan Off"), OperatingAction::IDLE);
}

TEST(OperatingMode, HeatWinsOverCoolAndFan) {
  EXPECT_EQ(action_from_operating_mode("Heat Cool"), OperatingAction::HEATING);
  EXPECT_EQ(action_from_operating_mode("Heat Fan"), OperatingAction::HEATING);
  EXPECT_EQ(action_from_operating_mode("Cool Fan"), OperatingAction::COOLING);
}

TEST(OperatingMode, UnknownIsIdle) {
  EXPECT_EQ(action_from_operating_mode(""), OperatingAction::IDLE);
  EXPECT_EQ(action_from_operating_mode("Standby"), OperatingAction::IDLE);
  // Matching is case sensitive
  EXPECT_EQ(action_from_operating_mode("heat"), OperatingAction::IDLE);
  EXPECT_EQ(action_from_operating_mode("OFF heat"), OperatingAction::IDLE);
}

// ── Action transitions ──────────────────────────────────────────────────────

TEST(Transition, LeavingIdleResetsEverything) {
  EXPECT_EQ(lock_reset_for_transition(ActionClass::IDLE, ActionClass::ACTIVE), LockReset::ALL);
  EXPECT_EQ(lock_reset_for_transition(ActionClass::IDLE, ActionClass::OFF), LockReset::ALL);
}

TEST(Transition, EnteringIdleFromActiveResetsDebounce) {
  EXPECT_EQ(lock_reset_for_transition(ActionClass::ACTIVE, ActionClass::IDLE), LockReset::DEBOUNCE);
}

TEST(Transition, OthersResetNothing) {
  EXPECT_EQ(lock_reset_for_transition(ActionClass::OFF, ActionClass::IDLE), LockReset::NONE);
  EXPECT_EQ(lock_reset_for_transition(ActionClass::OFF, ActionClass::ACTIVE), LockReset::NONE);
  EXPECT_EQ(lock_reset_for_transition(ActionClass::ACTIVE, ActionClass::OFF), LockReset::NONE);
  EXPECT_EQ(lock_reset_for_transition(ActionClass::ACTIVE, ActionClass::ACTIVE), LockReset::NONE);
  // Idle to fan only and back is a change of climate action within the same class
  EXPECT_EQ(lock_reset_for_transition(ActionClass::IDLE, ActionClass::IDLE), LockReset::NONE);
  EXPECT_EQ(lock_reset_for_transition(ActionClass::OFF, ActionClass::OFF), LockReset::NONE);
}

// ── Averages and change detection ───────────────────────────────────────────

TEST(Average, EmptyIsNan) { EXPECT_TRUE(std::isnan(NanAverage().result())); }

TEST(Average, OnlyNanIsNan) {
  NanAverage average;
  average.add(NAN);
  average.add(NAN);
  EXPECT_TRUE(std::isnan(average.result()));
}

TEST(Average, IgnoresNan) {
  NanAverage average;
  average.add(20.0f);
  average.add(NAN);
  average.add(23.0f);
  EXPECT_FLOAT_EQ(average.result(), 21.5f);
}

TEST(Average, ChangeDetection) {
  EXPECT_FALSE(average_changed(NAN, NAN));
  EXPECT_TRUE(average_changed(NAN, 20.0f));
  EXPECT_TRUE(average_changed(20.0f, NAN));
  EXPECT_FALSE(average_changed(20.0f, 20.0f));
  // Any difference at all is a change
  EXPECT_TRUE(average_changed(20.0f, 20.001f));
}

TEST(Target, ChangedWhenUnpublishedOrBeyondTolerance) {
  EXPECT_TRUE(target_changed(20.0f, NAN));
  EXPECT_FALSE(target_changed(20.0f, 20.0f));
  EXPECT_FALSE(target_changed(20.04f, 20.0f));
  EXPECT_FALSE(target_changed(19.96f, 20.0f));
  EXPECT_TRUE(target_changed(20.06f, 20.0f));
  EXPECT_TRUE(target_changed(19.94f, 20.0f));
}

TEST(ZoneSync, InSyncWithinTenthOfDegree) {
  EXPECT_FALSE(zone_target_out_of_sync(70.0f, 70.0f));
  EXPECT_FALSE(zone_target_out_of_sync(70.05f, 70.0f));
  EXPECT_TRUE(zone_target_out_of_sync(70.5f, 70.0f));
  EXPECT_TRUE(zone_target_out_of_sync(69.5f, 70.0f));
}

TEST(ZoneSync, UnreportedZoneIsOutOfSync) { EXPECT_TRUE(zone_target_out_of_sync(NAN, 70.0f)); }

TEST(ZoneSync, NothingToSyncToWithoutPrimary) {
  EXPECT_FALSE(zone_target_out_of_sync(NAN, NAN));
  EXPECT_FALSE(zone_target_out_of_sync(70.0f, NAN));
}

TEST(FanModeMatches, UnreportedNeverMatches) {
  EXPECT_FALSE(fan_mode_matches(-1, 0));
  EXPECT_FALSE(fan_mode_matches(-1, 255));
}

TEST(FanModeMatches, ComparesReportedValue) {
  EXPECT_TRUE(fan_mode_matches(0, 0));
  EXPECT_TRUE(fan_mode_matches(3, 3));
  EXPECT_FALSE(fan_mode_matches(2, 3));
}

// ── Fan mode selection ──────────────────────────────────────────────────────

class SelectFanMode : public ::testing::Test {
 protected:
  uint8_t select(float delta) const {
    return select_fan_mode(delta, this->modes.data(), this->modes.data() + this->modes.size(), AUTOMATIC);
  }

  static constexpr uint8_t AUTOMATIC = 0;
  // Deliberately out of order: selection must not depend on the order of the entries
  std::vector<FanModeEntry> modes{{1.0f, 3}, {0.0f, 1}, {0.5f, 2}};
};

TEST_F(SelectFanMode, PicksHighestThresholdNotAboveDelta) {
  EXPECT_EQ(this->select(0.0f), 1);
  EXPECT_EQ(this->select(0.3f), 1);
  EXPECT_EQ(this->select(0.5f), 2);  // a threshold is inclusive
  EXPECT_EQ(this->select(0.99f), 2);
  EXPECT_EQ(this->select(1.0f), 3);
  EXPECT_EQ(this->select(10.0f), 3);
}

TEST_F(SelectFanMode, AutomaticWhenNoThresholdReached) {
  this->modes = {{0.5f, 2}, {1.0f, 3}};
  EXPECT_EQ(this->select(0.4f), AUTOMATIC);
  EXPECT_EQ(this->select(-1.0f), AUTOMATIC);
}

TEST_F(SelectFanMode, AutomaticWithNoEntries) {
  this->modes.clear();
  EXPECT_EQ(this->select(5.0f), AUTOMATIC);
}

TEST_F(SelectFanMode, FirstEntryWinsOnEqualThresholds) {
  this->modes = {{0.5f, 4}, {0.5f, 5}};
  EXPECT_EQ(this->select(1.0f), 4);
}

TEST_F(SelectFanMode, NanDeltaIsAutomatic) { EXPECT_EQ(this->select(NAN), AUTOMATIC); }

// ── Hottest and coldest zone ────────────────────────────────────────────────

static bool extremes(const std::vector<float> &temperatures, size_t &min_index, size_t &max_index) {
  return find_extreme_zones(temperatures.size(), [&](size_t i) { return temperatures[i]; }, min_index, max_index);
}

TEST(ExtremeZones, NoZones) {
  size_t min_index = 7;
  size_t max_index = 7;
  EXPECT_FALSE(extremes({}, min_index, max_index));
  EXPECT_EQ(min_index, 7u);
  EXPECT_EQ(max_index, 7u);
}

TEST(ExtremeZones, OneZoneIsBoth) {
  size_t min_index;
  size_t max_index;
  ASSERT_TRUE(extremes({21.0f}, min_index, max_index));
  EXPECT_EQ(min_index, 0u);
  EXPECT_EQ(max_index, 0u);
}

TEST(ExtremeZones, FindsColdestAndHottest) {
  size_t min_index;
  size_t max_index;
  ASSERT_TRUE(extremes({21.0f, 19.5f, 23.0f, 20.0f}, min_index, max_index));
  EXPECT_EQ(min_index, 1u);
  EXPECT_EQ(max_index, 2u);
}

TEST(ExtremeZones, FirstZoneWinsTies) {
  size_t min_index;
  size_t max_index;
  ASSERT_TRUE(extremes({20.0f, 22.0f, 20.0f, 22.0f}, min_index, max_index));
  EXPECT_EQ(min_index, 0u);
  EXPECT_EQ(max_index, 1u);
}

TEST(ExtremeZones, AllEqualPicksFirstForBoth) {
  size_t min_index;
  size_t max_index;
  ASSERT_TRUE(extremes({20.0f, 20.0f, 20.0f}, min_index, max_index));
  EXPECT_EQ(min_index, 0u);
  EXPECT_EQ(max_index, 0u);
}

// ── Zone lock ───────────────────────────────────────────────────────────────

TEST(ZoneLock, NotLockedInitially) {
  FanLocks locks;
  EXPECT_FALSE(locks.zones_locked(0));
  EXPECT_EQ(locks.min_zone(), FanLocks::NO_ZONE);
  EXPECT_EQ(locks.max_zone(), FanLocks::NO_ZONE);
}

TEST(ZoneLock, HoldsForFifteenMinutes) {
  FanLocks locks;
  uint64_t start = 1000;
  EXPECT_TRUE(locks.lock_zones(1, 2, start));
  EXPECT_EQ(locks.min_zone(), 1u);
  EXPECT_EQ(locks.max_zone(), 2u);
  EXPECT_TRUE(locks.zones_locked(start));
  EXPECT_TRUE(locks.zones_locked(start + 15 * MINUTE - 1));
  EXPECT_FALSE(locks.zones_locked(start + 15 * MINUTE));
}

TEST(ZoneLock, RelockReportsWhetherZonesChanged) {
  FanLocks locks;
  EXPECT_TRUE(locks.lock_zones(0, 1, 0));
  EXPECT_FALSE(locks.lock_zones(0, 1, 15 * MINUTE));
  // Relocking the same zones still extends the lock
  EXPECT_TRUE(locks.zones_locked(29 * MINUTE));
  EXPECT_TRUE(locks.lock_zones(2, 1, 30 * MINUTE));
  EXPECT_TRUE(locks.lock_zones(2, 0, 45 * MINUTE));
}

TEST(ZoneLock, ResetUnlocks) {
  FanLocks locks;
  locks.lock_zones(0, 1, 0);
  locks.reset();
  EXPECT_FALSE(locks.zones_locked(0));
  EXPECT_EQ(locks.min_zone(), FanLocks::NO_ZONE);
  EXPECT_EQ(locks.zone_lock_until(), 0u);
}

TEST(ZoneLock, DebounceResetKeepsZones) {
  FanLocks locks;
  locks.lock_zones(0, 1, 0);
  locks.reset_debounce();
  EXPECT_TRUE(locks.zones_locked(MINUTE));
}

// ── Fan mode debounce ───────────────────────────────────────────────────────

TEST(Debounce, FirstWriteGoesThrough) {
  FanLocks locks;
  EXPECT_FALSE(locks.has_fan_mode());
  EXPECT_EQ(locks.debounce(2, 100), FanLocks::Debounce::FIRST);
  EXPECT_TRUE(locks.has_fan_mode());
  EXPECT_EQ(locks.last_fan_mode(), 2);
  EXPECT_EQ(locks.fan_mode_lock_until(), 100 + 5 * MINUTE);
}

TEST(Debounce, SameModeIsUnchangedAndKeepsDeadline) {
  FanLocks locks;
  locks.debounce(2, 0);
  EXPECT_EQ(locks.debounce(2, 4 * MINUTE), FanLocks::Debounce::UNCHANGED);
  EXPECT_EQ(locks.debounce(2, 10 * MINUTE), FanLocks::Debounce::UNCHANGED);
  EXPECT_EQ(locks.fan_mode_lock_until(), 5 * MINUTE);
}

TEST(Debounce, ChangeWithinFiveMinutesIsDeferred) {
  FanLocks locks;
  locks.debounce(2, 0);
  EXPECT_EQ(locks.debounce(3, 5 * MINUTE - 1), FanLocks::Debounce::DEFERRED);
  EXPECT_EQ(locks.last_fan_mode(), 2);
  EXPECT_EQ(locks.fan_mode_lock_until(), 5 * MINUTE);
}

TEST(Debounce, ChangeAfterFiveMinutesGoesThroughAndRestartsTimer) {
  FanLocks locks;
  locks.debounce(2, 0);
  EXPECT_EQ(locks.debounce(3, 5 * MINUTE), FanLocks::Debounce::CHANGED);
  EXPECT_EQ(locks.last_fan_mode(), 3);
  EXPECT_EQ(locks.fan_mode_lock_until(), 10 * MINUTE);
  EXPECT_EQ(locks.debounce(2, 6 * MINUTE), FanLocks::Debounce::DEFERRED);
  EXPECT_EQ(locks.last_fan_mode(), 3);
}

TEST(Debounce, ResetLetsNextChangeThrough) {
  FanLocks locks;
  locks.debounce(2, 0);
  locks.reset_debounce();
  EXPECT_EQ(locks.debounce(3, MINUTE), FanLocks::Debounce::FIRST);
  EXPECT_EQ(locks.last_fan_mode(), 3);
}

// Every uint8 is a valid fan mode, so 255 must be debounced like any other
TEST(Debounce, FanMode255IsDebounced) {
  FanLocks locks;
  EXPECT_EQ(locks.debounce(255, 0), FanLocks::Debounce::FIRST);
  EXPECT_EQ(locks.debounce(255, MINUTE), FanLocks::Debounce::UNCHANGED);
  EXPECT_EQ(locks.debounce(1, MINUTE), FanLocks::Debounce::DEFERRED);
  EXPECT_EQ(locks.last_fan_mode(), 255);
  EXPECT_EQ(locks.debounce(1, 5 * MINUTE), FanLocks::Debounce::CHANGED);
  EXPECT_EQ(locks.debounce(255, 6 * MINUTE), FanLocks::Debounce::DEFERRED);
  EXPECT_EQ(locks.last_fan_mode(), 1);
}

TEST(Debounce, ResetAfterFanMode255) {
  FanLocks locks;
  locks.debounce(255, 0);
  locks.reset_debounce();
  EXPECT_FALSE(locks.has_fan_mode());
  EXPECT_EQ(locks.debounce(1, MINUTE), FanLocks::Debounce::FIRST);
}

// ── Applying transitions ────────────────────────────────────────────────────

TEST(Apply, AllForgetsZonesAndSpeed) {
  FanLocks locks;
  locks.lock_zones(0, 1, 0);
  locks.debounce(2, 0);
  locks.apply(LockReset::ALL);
  EXPECT_FALSE(locks.zones_locked(0));
  EXPECT_FALSE(locks.has_fan_mode());
  EXPECT_EQ(locks.fan_mode_lock_until(), 0u);
}

TEST(Apply, DebounceForgetsSpeedOnly) {
  FanLocks locks;
  locks.lock_zones(0, 1, 0);
  locks.debounce(2, 0);
  locks.apply(LockReset::DEBOUNCE);
  EXPECT_TRUE(locks.zones_locked(0));
  EXPECT_FALSE(locks.has_fan_mode());
}

TEST(Apply, NoneKeepsEverything) {
  FanLocks locks;
  locks.lock_zones(0, 1, 0);
  locks.debounce(2, 0);
  locks.apply(LockReset::NONE);
  EXPECT_TRUE(locks.zones_locked(0));
  EXPECT_EQ(locks.last_fan_mode(), 2);
}

}  // namespace esphome::econet_zone_control::testing
