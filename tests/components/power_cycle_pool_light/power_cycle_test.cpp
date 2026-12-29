// Unit tests for PowerCycleCore, the logic of power_cycle_pool_light.
//
// FakeLight stands in for the ESPHome side: a millisecond clock, one-shot timers that replace
// each other like Component::set_timeout with an id, a light state (on/off and effect) and the
// color saved to flash. Every change of the output is recorded with the time it happened; writing
// the state the output already has (which the logic does, harmlessly) is not recorded.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "power_cycle_core.h"

namespace esphome::power_cycle_pool_light::testing {

struct Write {
  uint32_t at;
  bool state;
  bool operator==(const Write &other) const = default;
};

std::ostream &operator<<(std::ostream &out, const Write &write) {
  return out << (write.state ? "on" : "off") << "@" << write.at;
}

class FakeLight : public PowerCycleCore {
 public:
  // ── The fake world ──
  uint32_t now{0};
  std::map<Timer, uint32_t> timers;  // due times of the pending timers
  std::vector<Write> writes;
  std::optional<bool> output;  // the last state written, nothing before the first write
  std::optional<uint8_t> saved_color;
  int saves{0};
  bool light_on{false};
  uint32_t effect{0};
  std::vector<uint8_t> selected_effects;
  std::vector<uint32_t> delays;
  std::vector<uint8_t> resets_started;

  uint8_t current_color() const { return this->current_color_; }

  /// What the light state does when it is turned on or off, or an effect is picked.
  void set_light(bool on, uint32_t effect_index) {
    this->light_on = on;
    this->effect = effect_index;
    this->apply_state();
  }
  void turn_on() { this->set_light(true, this->effect); }
  void turn_off() { this->set_light(false, this->effect); }
  void select(uint32_t effect_index) { this->set_light(true, effect_index); }

  /// Advance the clock by `ms`, firing every timer that falls due on the way, in order.
  void advance(uint32_t ms) {
    const uint32_t end = this->now + ms;
    while (true) {
      auto next = this->timers.end();
      for (auto it = this->timers.begin(); it != this->timers.end(); ++it) {
        if (it->second <= end && (next == this->timers.end() || it->second < next->second))
          next = it;
      }
      if (next == this->timers.end())
        break;
      Timer timer = next->first;
      this->now = next->second;
      this->timers.erase(next);
      this->on_timer(timer);
    }
    this->now = end;
  }

  /// Advance until no timer is pending (bounded, so a loop fails instead of hanging).
  void settle() {
    for (int i = 0; i < 10000 && !this->timers.empty(); i++) {
      uint32_t due = this->timers.begin()->second;
      for (auto &[timer, at] : this->timers)
        due = std::min(due, at);
      this->advance(due - this->now);
    }
    ASSERT_TRUE(this->timers.empty()) << "timers never settled";
  }

  /// The number of on->off->on pulses written since `from`.
  int pulses_since(size_t from) const {
    int pulses = 0;
    for (size_t i = from + 1; i < this->writes.size(); i++) {
      if (!this->writes[i - 1].state && this->writes[i].state)
        pulses++;
    }
    return pulses;
  }

 protected:
  uint32_t now_ms() override { return this->now; }
  void write_output(bool state) override {
    if (this->output != state)
      this->writes.push_back({this->now, state});
    this->output = state;
  }
  void save_color(uint8_t color) override {
    this->saved_color = color;
    this->saves++;
  }
  void schedule_timer(Timer timer, uint32_t delay) override { this->timers[timer] = this->now + delay; }
  void cancel_timer(Timer timer) override { this->timers.erase(timer); }
  bool target_state() override { return this->light_on; }
  uint32_t effect_index() override { return this->effect; }
  void select_effect(uint8_t index) override {
    this->selected_effects.push_back(index);
    this->set_light(true, index);
  }
  void on_turn_on_delayed(uint32_t remaining) override { this->delays.push_back(remaining); }
  void on_color_reset_started(uint8_t target) override { this->resets_started.push_back(target); }
};

static constexpr uint32_t MIN_OFF = 5500;
static constexpr uint32_t STEP = 200;

/// An 8-color light configured like devices/pool-lights.yaml (SR Smith TREO).
class PowerCycleTest : public ::testing::Test {
 protected:
  void SetUp() override {
    this->light.set_color_count(8);
    this->light.set_min_off_time(MIN_OFF);
    this->light.set_color_change_time(STEP);
    this->light.init_reset_steps(7);
    this->light.add_reset_step(false, 5500);
    this->light.add_reset_step(true, 250);
    this->light.add_reset_step(false, 250);
    this->light.add_reset_step(true, 250);
    this->light.add_reset_step(false, 250);
    this->light.add_reset_step(true, 250);
    this->light.add_reset_step(false, 5500);
    this->light.now = 1000;
  }

  /// Boot with `color` restored from flash, off, and let the minimum off time pass.
  void boot_on_color(uint8_t color) {
    this->light.restore(true, color, false);
    this->light.advance(MIN_OFF);
    this->light.writes.clear();
    this->light.saves = 0;
  }

  /// Boot on `color` and turn on showing it, then clear the record.
  void on_at_color(uint8_t color) {
    this->boot_on_color(color);
    this->light.select(color);
    this->light.writes.clear();
    this->light.saves = 0;
  }

  FakeLight light;
};

// ── Boot ──

TEST_F(PowerCycleTest, BootWithoutSavedColorStartsOnTheFirstColor) {
  this->light.restore(false, 0, false);
  EXPECT_EQ(this->light.current_color(), 1);
  EXPECT_EQ(this->light.saved_color, 1);
  EXPECT_EQ(this->light.writes, (std::vector<Write>{{1000, false}}));
}

TEST_F(PowerCycleTest, BootWithSavedColorKeepsItWithoutSaving) {
  this->light.restore(true, 5, false);
  EXPECT_EQ(this->light.current_color(), 5);
  EXPECT_EQ(this->light.saves, 0);
}

TEST_F(PowerCycleTest, BootRestoredOnTurnsTheOutputOnAtOnce) {
  this->light.restore(true, 2, true);
  EXPECT_EQ(this->light.writes, (std::vector<Write>{{1000, true}}));
  EXPECT_TRUE(this->light.output_state());
}

// ── Turning on and off ──

TEST_F(PowerCycleTest, TurnOnRightAfterBootWaitsForTheMinimumOffTime) {
  this->light.restore(true, 3, false);
  this->light.writes.clear();
  this->light.advance(1000);
  this->light.turn_on();

  EXPECT_TRUE(this->light.writes.empty());
  EXPECT_EQ(this->light.delays, (std::vector<uint32_t>{MIN_OFF - 1000}));
  this->light.advance(MIN_OFF - 1000 - 1);
  EXPECT_TRUE(this->light.writes.empty());
  this->light.advance(1);
  EXPECT_EQ(this->light.writes, (std::vector<Write>{{1000 + MIN_OFF, true}}));
}

TEST_F(PowerCycleTest, TurnOnWithoutEffectSelectsTheCurrentColor) {
  this->boot_on_color(4);
  this->light.turn_on();

  EXPECT_EQ(this->light.writes, (std::vector<Write>{{this->light.now, true}}));
  EXPECT_EQ(this->light.selected_effects, (std::vector<uint8_t>{4}));
  EXPECT_EQ(this->light.effect, 4u);
  // Turning on on the current color takes no pulses
  this->light.settle();
  EXPECT_EQ(this->light.writes.size(), 1u);
  EXPECT_EQ(this->light.current_color(), 4);
}

TEST_F(PowerCycleTest, TurnOffSwitchesTheOutputOffAtOnce) {
  this->on_at_color(2);
  this->light.turn_off();
  EXPECT_EQ(this->light.writes, (std::vector<Write>{{this->light.now, false}}));
}

TEST_F(PowerCycleTest, QuickOffOnIsDeferredAndKeepsTheColor) {
  this->on_at_color(2);
  this->light.turn_off();
  uint32_t off_at = this->light.now;
  this->light.advance(2000);
  this->light.turn_on();
  EXPECT_EQ(this->light.delays, (std::vector<uint32_t>{MIN_OFF - 2000}));
  this->light.settle();

  EXPECT_EQ(this->light.writes, (std::vector<Write>{{off_at, false}, {off_at + MIN_OFF, true}}));
  EXPECT_EQ(this->light.current_color(), 2);
}

TEST_F(PowerCycleTest, TurnOffCancelsADeferredTurnOn) {
  this->on_at_color(2);
  this->light.turn_off();
  this->light.advance(1000);
  this->light.turn_on();
  this->light.advance(1000);
  this->light.turn_off();
  this->light.settle();

  // Only the first off: the second off finds the output already off
  for (const Write &write : this->light.writes)
    EXPECT_FALSE(write.state);
  EXPECT_FALSE(this->light.output_state());
}

TEST_F(PowerCycleTest, MinimumOffTimeSurvivesTheMillisWrap) {
  this->light.now = UINT32_MAX - 1000;
  this->light.restore(true, 1, true);
  this->light.select(1);
  this->light.turn_off();
  this->light.advance(3000);  // wraps
  this->light.writes.clear();
  this->light.turn_on();
  EXPECT_EQ(this->light.delays, (std::vector<uint32_t>{MIN_OFF - 3000}));
  this->light.settle();
  EXPECT_EQ(this->light.writes.size(), 1u);
  EXPECT_TRUE(this->light.writes.back().state);
}

// ── Changing colors ──

TEST_F(PowerCycleTest, SelectingAColorPulsesOncePerStep) {
  this->on_at_color(1);
  uint32_t t = this->light.now;
  this->light.select(3);
  EXPECT_TRUE(this->light.is_changing_colors());
  this->light.settle();

  EXPECT_EQ(this->light.writes, (std::vector<Write>{
                                    {t + STEP, false},
                                    {t + 2 * STEP, true},
                                    {t + 3 * STEP, false},
                                    {t + 4 * STEP, true},
                                }));
  EXPECT_EQ(this->light.current_color(), 3);
  EXPECT_EQ(this->light.saved_color, 3);
  EXPECT_FALSE(this->light.is_changing_colors());
}

struct ColorStep {
  uint8_t from;
  uint8_t to;
  int pulses;
};

class PowerCycleStepsTest : public PowerCycleTest, public ::testing::WithParamInterface<ColorStep> {};

TEST_P(PowerCycleStepsTest, PulsesForward) {
  const ColorStep &step = GetParam();
  this->on_at_color(step.from);
  this->light.select(step.to);
  this->light.settle();

  EXPECT_EQ(this->light.pulses_since(0), step.pulses);
  EXPECT_EQ(this->light.current_color(), step.to);
  EXPECT_TRUE(this->light.output_state());
}

INSTANTIATE_TEST_SUITE_P(Colors, PowerCycleStepsTest,
                         ::testing::Values(ColorStep{1, 2, 1}, ColorStep{1, 8, 7}, ColorStep{2, 1, 7},
                                           ColorStep{8, 1, 1}, ColorStep{7, 2, 3}, ColorStep{5, 4, 7},
                                           ColorStep{3, 3, 0}),
                         [](const ::testing::TestParamInfo<ColorStep> &info) {
                           return "From" + std::to_string(info.param.from) + "To" + std::to_string(info.param.to);
                         });

TEST_F(PowerCycleTest, SelectingAColorWhileOffTurnsOnThenSteps) {
  this->boot_on_color(1);
  this->light.turn_off();
  uint32_t t = this->light.now;
  this->light.select(2);
  this->light.settle();
  EXPECT_EQ(this->light.writes, (std::vector<Write>{
                                    {t, true},
                                    {t + STEP, false},
                                    {t + 2 * STEP, true},
                                }));
  EXPECT_EQ(this->light.current_color(), 2);
}

TEST_F(PowerCycleTest, StateChangesAreIgnoredWhileChangingColors) {
  this->on_at_color(1);
  this->light.select(2);
  this->light.advance(STEP);  // output off for the step
  size_t writes = this->light.writes.size();
  this->light.turn_on();
  this->light.select(2);
  EXPECT_EQ(this->light.writes.size(), writes);
}

TEST_F(PowerCycleTest, NewTargetDuringAChangeIsFollowed) {
  this->on_at_color(1);
  this->light.select(3);
  this->light.advance(2 * STEP);  // on color 2
  EXPECT_EQ(this->light.current_color(), 2);
  this->light.effect = 5;  // what LightState does on an effect change; write_state is ignored
  this->light.settle();
  EXPECT_EQ(this->light.current_color(), 5);
  EXPECT_EQ(this->light.pulses_since(0), 4);
}

TEST_F(PowerCycleTest, TurnOffDuringAChangeFinishesTheStepsThenTurnsOff) {
  this->on_at_color(1);
  uint32_t t = this->light.now;
  this->light.select(3);
  this->light.advance(STEP + 50);
  this->light.turn_off();  // ignored while changing
  this->light.settle();

  EXPECT_EQ(this->light.writes, (std::vector<Write>{
                                    {t + STEP, false},
                                    {t + 2 * STEP, true},
                                    {t + 3 * STEP, false},
                                    {t + 4 * STEP, true},
                                    {t + 5 * STEP, false},
                                }));
  EXPECT_EQ(this->light.current_color(), 3);
  EXPECT_FALSE(this->light.is_changing_colors());
}

TEST_F(PowerCycleTest, OutOfRangeEffectKeepsTheCurrentColor) {
  this->on_at_color(4);
  this->light.select(9);
  this->light.settle();
  EXPECT_TRUE(this->light.writes.empty());
  EXPECT_EQ(this->light.current_color(), 4);
}

TEST_F(PowerCycleTest, OutOfRangeSavedColorFallsBackToTheFirst) {
  this->boot_on_color(9);
  this->light.turn_on();
  EXPECT_EQ(this->light.current_color(), 1);
  EXPECT_EQ(this->light.saved_color, 1);
  EXPECT_EQ(this->light.selected_effects, (std::vector<uint8_t>{1}));
}

TEST_F(PowerCycleTest, ZeroSavedColorFallsBackToTheFirst) {
  this->boot_on_color(0);
  this->light.select(2);
  this->light.settle();
  EXPECT_EQ(this->light.pulses_since(0), 1);
  EXPECT_EQ(this->light.current_color(), 2);
}

TEST_F(PowerCycleTest, TwoColorLightAlternates) {
  this->light.set_color_count(2);
  this->on_at_color(2);
  this->light.select(1);
  this->light.settle();
  EXPECT_EQ(this->light.pulses_since(0), 1);
  EXPECT_EQ(this->light.current_color(), 1);
}

TEST_F(PowerCycleTest, MaxColorCountWrapsWithoutOverflow) {
  this->light.set_color_count(255);
  this->on_at_color(255);
  this->light.select(1);
  this->light.settle();
  EXPECT_EQ(this->light.pulses_since(0), 1);
  EXPECT_EQ(this->light.current_color(), 1);
}

// ── Color reset ──

TEST_F(PowerCycleTest, ResetRunsTheSequenceThenStepsBackToTheTarget) {
  this->on_at_color(3);
  uint32_t t = this->light.now;
  ASSERT_TRUE(this->light.start_color_reset());
  EXPECT_EQ(this->light.resets_started, (std::vector<uint8_t>{3}));
  this->light.settle();

  // The sequence, back on after its final 5.5 s off (enough for min_off_time), then two steps
  uint32_t end = t + 5500 + 5 * 250 + 5500;
  EXPECT_EQ(this->light.writes, (std::vector<Write>{
                                    {t, false},
                                    {t + 5500, true},
                                    {t + 5750, false},
                                    {t + 6000, true},
                                    {t + 6250, false},
                                    {t + 6500, true},
                                    {t + 6750, false},
                                    {end, true},
                                    {end + STEP, false},
                                    {end + 2 * STEP, true},
                                    {end + 3 * STEP, false},
                                    {end + 4 * STEP, true},
                                }));
  EXPECT_EQ(this->light.current_color(), 3);
  EXPECT_FALSE(this->light.is_changing_colors());
}

TEST_F(PowerCycleTest, ResetWhileOffEndsOffOnTheFirstColor) {
  this->on_at_color(4);
  this->light.turn_off();
  ASSERT_TRUE(this->light.start_color_reset());
  this->light.settle();

  EXPECT_FALSE(this->light.writes.back().state);
  EXPECT_FALSE(this->light.output_state());
  EXPECT_EQ(this->light.current_color(), 1);
  EXPECT_EQ(this->light.saved_color, 1);

  // The next turn on steps back to the selected color
  this->light.writes.clear();
  this->light.turn_on();
  this->light.settle();
  EXPECT_EQ(this->light.pulses_since(0), 3);
  EXPECT_EQ(this->light.current_color(), 4);
}

TEST_F(PowerCycleTest, ResetIsRefusedDuringAColorChange) {
  this->on_at_color(1);
  this->light.select(3);
  EXPECT_FALSE(this->light.start_color_reset());
  EXPECT_TRUE(this->light.resets_started.empty());
  this->light.settle();
  EXPECT_EQ(this->light.current_color(), 3);
}

TEST_F(PowerCycleTest, ResetIsRefusedWhileAResetRuns) {
  this->on_at_color(1);
  ASSERT_TRUE(this->light.start_color_reset());
  EXPECT_FALSE(this->light.start_color_reset());
}

TEST_F(PowerCycleTest, ResetCancelsADeferredTurnOn) {
  this->on_at_color(2);
  this->light.turn_off();
  this->light.turn_on();  // deferred by the minimum off time
  ASSERT_EQ(this->light.delays.size(), 1u);
  ASSERT_TRUE(this->light.start_color_reset());
  this->light.advance(MIN_OFF - 1);
  // Still inside the first (5.5 s off) step: no turn on from the cancelled timer
  for (const Write &write : this->light.writes)
    EXPECT_FALSE(write.state);
}

TEST_F(PowerCycleTest, ShortFinalResetStepWaitsForTheMinimumOffTime) {
  this->light.init_reset_steps(2);
  this->light.add_reset_step(true, 100);
  this->light.add_reset_step(false, 1000);
  this->on_at_color(1);
  uint32_t t = this->light.now;
  ASSERT_TRUE(this->light.start_color_reset());
  this->light.settle();
  // The first step leaves the output on, as it was
  EXPECT_EQ(this->light.writes, (std::vector<Write>{{t + 100, false}, {t + 100 + MIN_OFF, true}}));
}

TEST_F(PowerCycleTest, ResetStepsBeyondTheReservedCountAreDropped) {
  this->light.init_reset_steps(1);
  this->light.add_reset_step(false, 100);
  this->light.add_reset_step(true, 100);
  this->on_at_color(1);
  this->light.turn_off();
  this->light.writes.clear();
  uint32_t t = this->light.now;
  ASSERT_TRUE(this->light.start_color_reset());
  this->light.settle();
  // Only the one step, which leaves the output off as it was: the sequence ends after 100 ms
  EXPECT_TRUE(this->light.writes.empty());
  EXPECT_EQ(this->light.now, t + 100);
  EXPECT_FALSE(this->light.is_changing_colors());
}

}  // namespace esphome::power_cycle_pool_light::testing
