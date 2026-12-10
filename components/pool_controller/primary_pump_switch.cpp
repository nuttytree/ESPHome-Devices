#include "pump_switch.h"
#include "pool_heater.h"

#include "esphome/core/log.h"

#include <cinttypes>

namespace esphome::pool_controller {

ESPHOME_LOG_TAG(TAG, "pool_controller.switch");

// Scheduler ids.
static constexpr uint32_t SEQUENCE_OFF_TIMEOUT_ID = 0;

void PrimaryPumpSwitch::add_auxiliary_pump_(AuxiliaryPumpSwitch *aux_switch) {
  if (aux_switch != nullptr) {
    this->auxiliary_pumps_.push_back(aux_switch);
  }
}

void PrimaryPumpSwitch::write_state(bool state) {
  if (state && this->is_disabled()) {
    ESP_LOGD(TAG, "'%s' turn-on blocked — disable-pumps sensor is active", LOG_STR_ARG(this->get_log_name()));
    this->publish_state(false);
    return;
  }

  if (!state) {
    // Turn auxiliary pumps and pool heater off immediately, then bring the
    // primary pump down after the sequence delay so everything settles first.
    bool heater_was_active = (this->pool_heater_ != nullptr && this->pool_heater_->is_heater_active());
    if (this->pool_heater_ != nullptr)
      this->pool_heater_->request_heater_off();

    bool any_aux_on = false;
    for (auto *aux : auxiliary_pumps_) {
      if (aux && aux->state) {
        aux->turn_off();
        any_aux_on = true;
      }
    }
    if (any_aux_on || heater_was_active) {
      ESP_LOGD(TAG, "Sequenced shutdown: auxiliaries/heater off now, primary off in %" PRIu32 " ms",
               this->sequence_delay_ms_);
      this->set_timeout(SEQUENCE_OFF_TIMEOUT_ID, this->sequence_delay_ms_, [this]() {
        this->output_->set_state(false);
        this->publish_state(false);
        this->motor_running_ = false;
        this->flow_running_ = false;
        this->track_runtime_(false);
        this->update_no_current_();
      });
      return;
    }
  }

  if (state)
    this->arm_new_run_();
  this->output_->set_state(state);
  this->publish_state(state);
  if (!this->has_current_sensor_() && !this->has_flow_sensor_()) {
    // No sensors at all — the command is the only evidence available for either job.
    if (state)
      this->turned_on_ms_ = millis_64();
    this->track_runtime_(state);
  } else if (!state) {
    // Output commanded off — stop runtime counting immediately regardless of sensor confirmation.
    this->motor_running_ = false;
    this->flow_running_ = false;
    this->track_runtime_(false);
  }
  // When a current or flow sensor is configured and state==true: runtime starts in loop() once the
  // sensor confirms the pump is actually running.
  this->update_no_current_();
}

}  // namespace esphome::pool_controller
