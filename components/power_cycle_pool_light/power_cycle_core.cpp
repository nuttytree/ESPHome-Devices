#include "power_cycle_core.h"

namespace esphome::power_cycle_pool_light {

void PowerCycleCore::init_reset_steps(size_t count) {
  this->reset_sequence_ = std::make_unique<ResetStep[]>(count);
  this->reset_step_capacity_ = count;
  this->reset_step_count_ = 0;
}

void PowerCycleCore::add_reset_step(bool state, uint32_t duration) {
  if (this->reset_step_count_ < this->reset_step_capacity_)
    this->reset_sequence_[this->reset_step_count_++] = ResetStep{state, duration};
}

void PowerCycleCore::restore(bool color_restored, uint8_t color, bool on) {
  if (color_restored) {
    this->current_color_ = color;
  } else {
    this->set_current_color_(1);
  }

  // The output was off while the device booted, but we don't know for how long, so treat
  // boot as the start of the off period rather than assume min_off_time has already passed.
  this->output_off_at_ = this->now_ms();

  // Set hardware to match the restored state from ESPHome
  this->set_output_state_(on);
}

void PowerCycleCore::apply_state() {
  if (this->is_changing_colors_)
    return;

  if (!this->target_state()) {
    this->cancel_timer(Timer::TURN_ON);
    this->set_output_state_(false);
    return;
  }

  // These lights advance to the next color when power is cut and restored quickly, so
  // don't turn the output back on until it has been off long enough for the light to
  // treat it as a real power off rather than a color change cycle.
  if (!this->output_state_) {
    uint32_t off_for = this->now_ms() - this->output_off_at_;
    if (off_for < this->min_off_time_) {
      uint32_t remaining = this->min_off_time_ - off_for;
      this->on_turn_on_delayed(remaining);
      this->schedule_timer(Timer::TURN_ON, remaining);
      return;
    }
  }

  this->set_output_state_(true);

  uint32_t effect = this->effect_index();
  uint8_t current_color = this->get_current_color_();
  if (effect == 0) {
    // If the light was turned on without specifying an effect, set the effect to match the current color
    this->select_effect(current_color);
  } else if (this->get_target_color_() != current_color) {
    this->is_changing_colors_ = true;
    this->next_color_change_step_ = ColorChangeStep::OFF;
    this->schedule_timer(Timer::COLOR_CHANGE, this->color_change_time_);
  }
}

void PowerCycleCore::on_timer(Timer timer) {
  switch (timer) {
    case Timer::TURN_ON:
      this->apply_state();
      break;
    case Timer::COLOR_CHANGE:
      switch (this->next_color_change_step_) {
        case ColorChangeStep::OFF:
          this->color_change_off_();
          break;
        case ColorChangeStep::ON:
          this->color_change_on_();
          break;
        case ColorChangeStep::FINISH:
          this->color_change_finish_();
          break;
      }
      break;
    case Timer::COLOR_RESET:
      this->run_reset_step_();
      break;
  }
}

void PowerCycleCore::set_output_state_(bool state) {
  if (this->output_state_ && !state) {
    this->output_off_at_ = this->now_ms();
  }
  this->output_state_ = state;
  this->write_output(state);
}

void PowerCycleCore::color_change_off_() {
  this->set_output_state_(false);
  this->next_color_change_step_ = ColorChangeStep::ON;
  this->schedule_timer(Timer::COLOR_CHANGE, this->color_change_time_);
}

void PowerCycleCore::color_change_on_() {
  this->set_output_state_(true);
  uint8_t old_color = this->get_current_color_();
  uint8_t new_color = old_color < this->color_count_ ? old_color + 1 : 1;
  this->set_current_color_(new_color);
  uint8_t target_color = this->get_target_color_();
  this->on_color_stepped(new_color, target_color);

  if (new_color != target_color) {
    this->next_color_change_step_ = ColorChangeStep::OFF;
    this->schedule_timer(Timer::COLOR_CHANGE, this->color_change_time_);
  } else if (this->target_state()) {
    this->is_changing_colors_ = false;
  } else {
    this->next_color_change_step_ = ColorChangeStep::FINISH;
    this->schedule_timer(Timer::COLOR_CHANGE, this->color_change_time_);
  }
}

void PowerCycleCore::color_change_finish_() {
  this->is_changing_colors_ = false;
  this->apply_state();
}

uint8_t PowerCycleCore::get_current_color_() {
  if (this->current_color_ < 1 || this->current_color_ > this->color_count_) {
    this->set_current_color_(1);
  }
  return this->current_color_;
}

void PowerCycleCore::set_current_color_(uint8_t color) {
  this->current_color_ = color;
  this->save_color(this->current_color_);
}

uint8_t PowerCycleCore::get_target_color_() {
  uint32_t index = this->effect_index();
  if (index >= 1 && index <= this->color_count_)
    return static_cast<uint8_t>(index);
  return this->get_current_color_();
}

bool PowerCycleCore::start_color_reset() {
  if (this->is_changing_colors_)
    return false;

  // Occasionally the current color can get out of sync with the physical light. To fix this we run the
  // reset sequence from the light's user guide, which puts the physical light back on the first color,
  // and then step the light back to the color it is supposed to be showing.
  this->on_color_reset_started(this->get_target_color_());
  this->cancel_timer(Timer::COLOR_CHANGE);
  this->cancel_timer(Timer::TURN_ON);
  this->is_changing_colors_ = true;
  this->reset_step_index_ = 0;
  this->run_reset_step_();
  return true;
}

void PowerCycleCore::run_reset_step_() {
  if (this->reset_step_index_ < this->reset_step_count_) {
    const ResetStep &step = this->reset_sequence_[this->reset_step_index_++];
    this->set_output_state_(step.state);
    this->schedule_timer(Timer::COLOR_RESET, step.duration);
    return;
  }

  // The sequence leaves the physical light on the first color; apply_state puts the output
  // back where the light state says it should be and steps to the target color if needed.
  this->set_current_color_(1);
  this->is_changing_colors_ = false;
  this->apply_state();
}

}  // namespace esphome::power_cycle_pool_light
