#include "power_cycle_pool_light.h"

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <cinttypes>

namespace esphome::power_cycle_pool_light {

ESPHOME_LOG_TAG(TAG, "power_cycle_pool_light");

light::LightTraits PowerCyclePoolLightOutput::get_traits() {
  auto traits = light::LightTraits();
  traits.set_supported_color_modes({light::ColorMode::ON_OFF});
  return traits;
}

void PowerCyclePoolLightOutput::setup() {
  this->register_service(&PowerCyclePoolLightOutput::color_reset, "color_reset");
}

// skipcq: cxx-c2014
void PowerCyclePoolLightOutput::setup_state(light::LightState *state) {
  this->state_ = state;

  this->color_pref_ = this->state_->make_entity_preference<uint8_t>();
  uint8_t color = 0;
  bool color_restored = this->color_pref_.load(&color);
  if (color_restored) {
    ESP_LOGD(TAG, "Restored color %u from flash", color);
  }

  bool restored_on = false;
  state->current_values_as_binary(&restored_on);
  this->restore(color_restored, color, restored_on);
}

void PowerCyclePoolLightOutput::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Power Cycle Pool Light:\n"
                "  Colors: %u\n"
                "  Current Color: %s\n"
                "  Minimum Off Time: %" PRIu32 "ms\n"
                "  Color Change Time: %" PRIu32 "ms\n"
                "  Reset Sequence:",
                this->color_count_, this->state_->get_effect_name_by_index(this->get_current_color_()).c_str(),
                this->min_off_time_, this->color_change_time_);
  for (size_t i = 0; i < this->reset_step_count_; i++) {
    const ResetStep &step = this->reset_sequence_[i];
    ESP_LOGCONFIG(TAG, "    %s for %" PRIu32 "ms", ONOFF(step.state), step.duration);
  }
}

void PowerCyclePoolLightOutput::write_state(light::LightState * /*state*/) { this->apply_state(); }

void PowerCyclePoolLightOutput::color_reset() {
  if (!this->start_color_reset()) {
    ESP_LOGW(TAG, "Color reset requested while a color change is already in progress; ignoring.");
  }
}

uint32_t PowerCyclePoolLightOutput::now_() { return millis(); }

void PowerCyclePoolLightOutput::write_output_(bool state) { this->output_->set_state(state); }

void PowerCyclePoolLightOutput::save_color_(uint8_t color) { this->color_pref_.save(&color); }

// The scheduler ids are the Timer values.
void PowerCyclePoolLightOutput::schedule_(Timer timer, uint32_t delay) {
  this->set_timeout(static_cast<uint32_t>(timer), delay, [this, timer]() { this->on_timer(timer); });
}

void PowerCyclePoolLightOutput::cancel_(Timer timer) { this->cancel_timeout(static_cast<uint32_t>(timer)); }

bool PowerCyclePoolLightOutput::target_state_() {
  bool target_state;
  this->state_->current_values_as_binary(&target_state);
  return target_state;
}

uint32_t PowerCyclePoolLightOutput::effect_index_() { return this->state_->get_current_effect_index(); }

void PowerCyclePoolLightOutput::select_effect_(uint8_t index) {
  auto call = this->state_->turn_on();
  call.set_effect(index);
  call.perform();
}

void PowerCyclePoolLightOutput::turn_on_delayed_(uint32_t remaining) {
  ESP_LOGD(TAG, "Delaying turn on by %" PRIu32 "ms to satisfy the minimum off time", remaining);
}

void PowerCyclePoolLightOutput::color_stepped_(uint8_t current, uint8_t target) {
  ESP_LOGV(TAG, "Color change step: current=%u, target=%u", current, target);
}

void PowerCyclePoolLightOutput::color_reset_started_(uint8_t target) {
  ESP_LOGI(TAG, "Starting color reset (target color: %u)", target);
}

}  // namespace esphome::power_cycle_pool_light
