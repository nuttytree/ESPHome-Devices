#pragma once

#include "power_cycle_core.h"

#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "esphome/components/api/custom_api_device.h"
#include "esphome/components/light/light_output.h"
#include "esphome/components/output/binary_output.h"

namespace esphome::power_cycle_pool_light {

// Connects PowerCycleCore, which holds the logic, to the light state, the output, the
// scheduler and flash.
class PowerCyclePoolLightOutput final : public PowerCycleCore,
                                        public light::LightOutput,
                                        public Component,
                                        public api::CustomAPIDevice {
 public:
  void set_output(output::BinaryOutput *output) { this->output_ = output; }

  light::LightTraits get_traits() override;
  void setup() override;
  void dump_config() override;
  void setup_state(light::LightState *state) override;
  void write_state(light::LightState *state) override;

  void color_reset();

 protected:
  uint32_t now_ms() override;
  void write_output(bool state) override;
  void save_color(uint8_t color) override;
  void schedule_timer(Timer timer, uint32_t delay) override;
  void cancel_timer(Timer timer) override;
  bool target_state() override;
  uint32_t effect_index() override;
  void select_effect(uint8_t index) override;
  void on_turn_on_delayed(uint32_t remaining) override;
  void on_color_stepped(uint8_t current, uint8_t target) override;
  void on_color_reset_started(uint8_t target) override;

  output::BinaryOutput *output_{nullptr};
  light::LightState *state_{nullptr};
  ESPPreferenceObject color_pref_;
};

class PowerCyclePoolLightEffect final : public light::LightEffect {
 public:
  explicit PowerCyclePoolLightEffect(const char *name) : LightEffect(name) {}
  void apply() override {}
};

}  // namespace esphome::power_cycle_pool_light
