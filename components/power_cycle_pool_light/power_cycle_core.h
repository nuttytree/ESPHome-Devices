#pragma once

// The power cycle logic of power_cycle_pool_light: which color the light is on, how many
// off/on pulses reach the selected one, the minimum off time and the reset sequence. Nothing
// here includes an ESPHome header, so all of it is unit tested on a desktop (see
// tests/components/power_cycle_pool_light).
//
// The hardware, the scheduler, the light state and flash are reached through the pure virtual
// hooks, which PowerCyclePoolLightOutput implements.

#include <cstddef>
#include <cstdint>
#include <memory>

namespace esphome::power_cycle_pool_light {

// One step of the reset sequence: hold the output in `state` for `duration` milliseconds.
struct ResetStep {
  bool state;
  uint32_t duration;
};

// The one-shot timers the logic uses. Scheduling a timer that is already pending replaces it.
enum class Timer : uint8_t { TURN_ON, COLOR_CHANGE, COLOR_RESET };

class PowerCycleCore {
 public:
  virtual ~PowerCycleCore() = default;

  void set_color_count(uint8_t color_count) { this->color_count_ = color_count; }
  void set_min_off_time(uint32_t min_off_time) { this->min_off_time_ = min_off_time; }
  void set_color_change_time(uint32_t color_change_time) { this->color_change_time_ = color_change_time; }
  void init_reset_steps(size_t count);
  void add_reset_step(bool state, uint32_t duration);

  // Call once at boot, with the color loaded from flash (if there was one) and the restored
  // on/off state of the light.
  void restore(bool color_restored, uint8_t color, bool on);
  // Call whenever the light state changes.
  void apply_state();
  // Call when a timer scheduled with schedule_timer() fires.
  void on_timer(Timer timer);
  // Run the reset sequence, which puts the physical light back on the first color, and then
  // step back to the target color. Returns false, and does nothing, while a color change or
  // reset is already in progress.
  bool start_color_reset();

  bool is_changing_colors() const { return this->is_changing_colors_; }
  bool output_state() const { return this->output_state_; }

 protected:
  // ── Hooks ──
  virtual uint32_t now_ms() = 0;
  virtual void write_output(bool state) = 0;
  virtual void save_color(uint8_t color) = 0;
  virtual void schedule_timer(Timer timer, uint32_t delay) = 0;
  virtual void cancel_timer(Timer timer) = 0;
  // Whether the light state says the light should be on.
  virtual bool target_state() = 0;
  // The light state's current effect, 0 for none and 1 for the first color.
  virtual uint32_t effect_index() = 0;
  // Select an effect on the light state (which calls apply_state() again).
  virtual void select_effect(uint8_t index) = 0;
  // Notifications, for logging.
  virtual void on_turn_on_delayed(uint32_t /*remaining*/) {}
  virtual void on_color_stepped(uint8_t /*current*/, uint8_t /*target*/) {}
  virtual void on_color_reset_started(uint8_t /*target*/) {}

  void set_output_state_(bool state);
  void color_change_off_();
  void color_change_on_();
  void color_change_finish_();
  void run_reset_step_();
  uint8_t get_current_color_();
  void set_current_color_(uint8_t color);
  uint8_t get_target_color_();

  // What the pending COLOR_CHANGE timer does when it fires.
  enum class ColorChangeStep : uint8_t { OFF, ON, FINISH };

  std::unique_ptr<ResetStep[]> reset_sequence_;
  size_t reset_step_count_{0};
  size_t reset_step_capacity_{0};
  uint32_t min_off_time_{0};
  uint32_t color_change_time_{0};
  // now_ms() when the output last went from on to off, used to enforce min_off_time_
  uint32_t output_off_at_{0};
  size_t reset_step_index_{0};
  uint8_t color_count_{0};
  uint8_t current_color_{1};
  ColorChangeStep next_color_change_step_{ColorChangeStep::OFF};
  bool output_state_{false};
  bool is_changing_colors_{false};
};

}  // namespace esphome::power_cycle_pool_light
