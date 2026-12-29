#include "pump_core.h"

#include <array>

#include <gtest/gtest.h>

namespace esphome::pool_controller::testing {

static constexpr uint8_t SUNDAY = 1;
static constexpr uint8_t MONDAY = 2;
static constexpr uint8_t FRIDAY = 6;
static constexpr uint8_t SATURDAY = 7;
static constexpr uint8_t EVERY_DAY = 0x7F;
// bit0 = Sunday, so Monday to Friday is bits 1 to 5
static constexpr uint8_t WEEKDAYS = 0x3E;
static constexpr uint8_t WEEKEND = 0x41;

static constexpr uint16_t hour(int h) { return static_cast<uint16_t>(h * 60); }

TEST(FindRuntime, NoRuntimesMatchesNothing) { EXPECT_EQ(find_runtime(nullptr, 0, hour(12), MONDAY), nullptr); }

TEST(FindRuntime, StartIsInclusiveAndEndIsExclusive) {
  const std::array<ScheduleRuntime, 1> runtimes{{{hour(4), hour(6), 60, EVERY_DAY}}};
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(3), MONDAY), nullptr);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(4), MONDAY), &runtimes[0]);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(5), MONDAY), &runtimes[0]);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(6), MONDAY), nullptr);
}

TEST(FindRuntime, EndOfDayWindowCoversTheLastSlot) {
  const std::array<ScheduleRuntime, 1> runtimes{{{hour(21), hour(24), 60, EVERY_DAY}}};
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(23), MONDAY), &runtimes[0]);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(0), MONDAY), nullptr);
}

TEST(FindRuntime, DayBitsRunFromSundayToSaturday) {
  const std::array<ScheduleRuntime, 2> runtimes{{
      {hour(6), hour(18), 40, WEEKDAYS},
      {hour(6), hour(22), 20, WEEKEND},
  }};
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(10), MONDAY), &runtimes[0]);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(10), FRIDAY), &runtimes[0]);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(10), SATURDAY), &runtimes[1]);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(10), SUNDAY), &runtimes[1]);
  // Weekday window has ended, and the weekend one doesn't apply on a Monday
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(19), MONDAY), nullptr);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(19), SUNDAY), &runtimes[1]);
}

TEST(FindRuntime, FirstMatchWins) {
  const std::array<ScheduleRuntime, 2> runtimes{{
      {hour(0), hour(24), 10, EVERY_DAY},
      {hour(8), hour(9), 50, EVERY_DAY},
  }};
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(8), MONDAY), &runtimes[0]);
}

TEST(FindRuntime, OnlyTheSlotStartMatters) {
  // A slot is matched on its start, so a window that starts mid-slot doesn't cover it
  const std::array<ScheduleRuntime, 1> runtimes{{{hour(8) + 30, hour(10), 60, EVERY_DAY}}};
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(8), MONDAY), nullptr);
  EXPECT_EQ(find_runtime(runtimes.data(), runtimes.size(), hour(9), MONDAY), &runtimes[0]);
}

TEST(RuntimeTarget, ConvertsMinutesPerHourToSeconds) {
  const ScheduleRuntime forty{hour(6), hour(18), 40, EVERY_DAY};
  const ScheduleRuntime full{hour(6), hour(18), 60, EVERY_DAY};
  const ScheduleRuntime none{hour(6), hour(18), 0, EVERY_DAY};
  EXPECT_EQ(runtime_target_seconds(&forty), 2400u);
  EXPECT_EQ(runtime_target_seconds(&full), 3600u);
  EXPECT_EQ(runtime_target_seconds(&none), 0u);
  EXPECT_EQ(runtime_target_seconds(nullptr), 0u);
}

TEST(SlotTarget, ZeroTargetIsAlwaysMet) {
  EXPECT_TRUE(slot_target_met(0, 0));
  EXPECT_TRUE(slot_target_met(0, 100));
}

TEST(SlotTarget, MetOnceRuntimeReachesTarget) {
  EXPECT_FALSE(slot_target_met(2400, 0));
  EXPECT_FALSE(slot_target_met(2400, 2399));
  EXPECT_TRUE(slot_target_met(2400, 2400));
  EXPECT_TRUE(slot_target_met(2400, 3000));
}

TEST(SlotTarget, FullWindowIsNeverMet) {
  EXPECT_FALSE(slot_target_met(SLOT_SECONDS, 0));
  EXPECT_FALSE(slot_target_met(SLOT_SECONDS, SLOT_SECONDS));
  EXPECT_FALSE(slot_target_met(SLOT_SECONDS, SLOT_SECONDS + 10));
}

}  // namespace esphome::pool_controller::testing
