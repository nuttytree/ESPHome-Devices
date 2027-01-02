#include "pool_control.h"

#include <cinttypes>
#include <cmath>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::pool_control {

ESPHOME_LOG_TAG(TAG, "pool_control");

/// How often the controller re-evaluates everything.
static constexpr uint32_t TICK_INTERVAL_MS = 1000;
/// Every this many ticks each relay is written again even though it has not changed, so that
/// an output that missed a write (an I/O expander that glitched) converges back.
static constexpr uint8_t REASSERT_TICKS = 10;
/// Preference key of the service mode flag: "pool_control.service_mode" has no entity to hang on.
static constexpr uint32_t SERVICE_MODE_KEY = 0x7C3A91E5;

static const char *proof_to_string(RunningProof proof) {
  switch (proof) {
    case RunningProof::FLOW:
      return "flow sensor";
    case RunningProof::CURRENT:
      return "current sensor";
    default:
      return "relay state";
  }
}

// ── Equipment ────────────────────────────────────────────────────────────────

bool Equipment::interlocked_() const {
#ifdef USE_BINARY_SENSOR
  for (auto *interlock : this->interlocks_) {
    if (!interlock->has_state() || interlock->state)
      return true;
  }
#endif
  return false;
}

Signal Equipment::feedback_signal_() const {
#ifdef USE_BINARY_SENSOR
  if (this->feedback_sensor_ != nullptr && this->feedback_sensor_->has_state())
    return this->feedback_sensor_->state ? Signal::ON : Signal::OFF;
#endif
  return Signal::UNKNOWN;
}

void Equipment::write_output_(bool on, bool force) {
  if (this->output_written_ && this->output_state_ == on && !force)
    return;
  this->output_written_ = true;
  this->output_state_ = on;
  if (on) {
    this->output_->turn_on();
  } else {
    this->output_->turn_off();
  }
}

void Equipment::publish_status_(Status status, Problem warning, bool problem, bool force) {
  if (force || status != this->published_status_) {
    this->published_status_ = status;
    ESP_LOGI(TAG, "'%s': %s", this->name_, status_to_string(status));
#ifdef USE_TEXT_SENSOR
    if (this->status_text_sensor_ != nullptr)
      this->status_text_sensor_->publish_state(status_to_string(status));
#endif
    this->state_callback_.call(status_to_string(status));
  }
  if (force || problem != this->published_problem_) {
    this->published_problem_ = problem;
#ifdef USE_BINARY_SENSOR
    if (this->problem_binary_sensor_ != nullptr)
      this->problem_binary_sensor_->publish_state(problem);
#endif
  }
  if (warning != this->published_warning_) {
    this->published_warning_ = warning;
    if (warning != Problem::NONE) {
      ESP_LOGW(TAG, "'%s' warning: %s", this->name_, problem_to_string(warning));
      this->parent_->warning_callback_.call(this->name_, problem_to_string(warning));
    }
  }
}

// ── Pump ─────────────────────────────────────────────────────────────────────

void Pump::setup_() {
  this->pref_ = global_preferences->make_preference<Saved>(this->preference_key_);
  Saved saved{};
  if (this->pref_.load(&saved) && saved.mode <= static_cast<uint8_t>(PumpMode::ON)) {
    this->set_mode(static_cast<PumpMode>(saved.mode));
    this->set_active_schedule(saved.schedule);
    // Only the reasons a pump can be stopped for; anything else is not ours
    const auto reason = static_cast<Problem>(saved.fault);
    const auto state = static_cast<FaultState>(saved.fault_state);
    if ((reason == Problem::NO_FLOW || reason == Problem::NO_CURRENT || reason == Problem::SENSOR_LOST) &&
        (state == FaultState::RETRY_WAIT || state == FaultState::LATCHED))
      this->restore_fault(reason, state, saved.retries, millis_64());
  }
  this->saved_ = this->snapshot_();
  // A fault that was there before the restart has been reported: on_fault is for new ones
  this->published_fault_state_ = this->fault_state();
#ifdef USE_SENSOR
  if (this->current_sensor_ != nullptr) {
    // Timestamp every reading: a sensor that has stopped publishing must not be trusted.
    this->current_sensor_->add_on_state_callback([this](float) {
      this->current_seen_ms_ = millis_64();
      this->current_seen_ = true;
    });
  }
#endif
  this->write_output_(false, true);
}

void Pump::dump_config_() {
  ESP_LOGCONFIG(TAG,
                "  Pump '%s':\n"
                "    Requires: %s\n"
                "    Running Proof: %s\n"
                "    Not Running Action: %s\n"
                "    Schedules: %u",
                this->name_, this->upstream_ != nullptr ? static_cast<Pump *>(this->upstream_)->name_ : "nothing",
                proof_to_string(this->running_proof()),
                this->not_running_action_ == NotRunningAction::FAULT ? "fault" : "warn", this->schedule_count_);
  if (this->upstream_ != nullptr) {
    ESP_LOGCONFIG(TAG,
                  "    Lead Time: %" PRIu32 " ms\n"
                  "    Run-on Time: %" PRIu32 " ms",
                  this->lead_time_ms_, this->run_on_time_ms_);
  }
  ESP_LOGCONFIG(TAG,
                "    Minimum On Time: %" PRIu32 " ms\n"
                "    Minimum Off Time: %" PRIu32 " ms",
                this->min_on_ms_, this->min_off_ms_);
  if (this->running_proof() != RunningProof::RELAY) {
    ESP_LOGCONFIG(TAG,
                  "    Prime Timeout: %" PRIu32 " ms\n"
                  "    Loss Timeout: %" PRIu32 " ms\n"
                  "    Retry Delay: %" PRIu32 " ms\n"
                  "    Max Retries: %u",
                  this->prime_timeout_ms_, this->loss_timeout_ms_, this->retry_delay_ms_, this->max_retries_);
  }
#ifdef USE_BINARY_SENSOR
  if (this->feedback_sensor_ != nullptr)
    ESP_LOGCONFIG(TAG, "    Feedback Timeout: %" PRIu32 " ms", this->feedback_timeout_ms_);
#endif
}

void Pump::sample_(uint64_t now) {
  this->set_feedback(this->feedback_signal_());
#ifdef USE_BINARY_SENSOR
  if (this->flow_sensor_ != nullptr) {
    if (!this->flow_sensor_->has_state()) {
      this->set_flow(Signal::UNKNOWN);
    } else {
      this->set_flow(this->flow_sensor_->state ? Signal::ON : Signal::OFF);
    }
  }
#endif
#ifdef USE_SENSOR
  if (this->current_sensor_ != nullptr) {
    const float amps = this->current_sensor_->state;
    if (!this->current_seen_ || now - this->current_seen_ms_ > this->sensor_timeout_ms_ || std::isnan(amps)) {
      this->set_current(Signal::UNKNOWN);
    } else {
      this->set_current(amps >= this->current_on_threshold_ ? Signal::ON : Signal::OFF);
    }
  }
#endif
}

void Pump::command_mode(PumpMode mode) {
  this->set_mode(mode);
  this->save_();
  this->publish_selects_();
}

void Pump::command_schedule(size_t index) {
  this->set_active_schedule(static_cast<uint8_t>(index));
  this->save_();
  this->publish_selects_();
}

void Pump::command_run_for(uint32_t ms) { this->run_for(ms, millis_64()); }

void Pump::command_reset_fault() {
  if (this->fault_state() == FaultState::NONE)
    return;
  if (!this->reset_fault()) {
    ESP_LOGW(TAG, "'%s': fault not reset, its cause is still there", this->name_);
    return;
  }
  ESP_LOGI(TAG, "'%s': fault reset", this->name_);
  this->save_();
}

Pump::Saved Pump::snapshot_() const {
  // The retries are kept only with a fault: a pump that runs between two retries is not
  // worth a write to flash.
  const FaultState state = this->fault_state();
  const bool fault = state != FaultState::NONE;
  return {static_cast<uint8_t>(this->mode()), this->active_schedule(),
          static_cast<uint8_t>(fault ? this->problem() : Problem::NONE), static_cast<uint8_t>(state),
          static_cast<uint8_t>(fault ? this->retries() : 0)};
}

void Pump::save_() {
  const Saved saved = this->snapshot_();
  if (saved == this->saved_)
    return;
  this->saved_ = saved;
  this->pref_.save(&saved);
  // These change only when the user acts or a fault comes or goes, so write them through at once
  // and do not leave them to the flash write interval.
  global_preferences->sync();
}

void Pump::publish_selects_() {
#ifdef USE_SELECT
  if (this->mode_select_ != nullptr)
    this->mode_select_->publish_state(static_cast<size_t>(this->mode()));
  if (this->schedule_select_ != nullptr && this->schedule_count() > 0)
    this->schedule_select_->publish_state(static_cast<size_t>(this->active_schedule()));
#endif
}

void Pump::publish_(bool force) {
  // A fault is reported once, when it stops the pump; a retry that fails reports it again.
  const FaultState fault_state = this->fault_state();
  if (fault_state != this->published_fault_state_) {
    if (fault_state != FaultState::NONE) {
      const char *reason = problem_to_string(this->problem());
      ESP_LOGE(TAG, "'%s' fault: %s%s", this->name_, reason,
               fault_state == FaultState::LATCHED ? ", latched until reset" : ", will retry");
      this->parent_->fault_callback_.call(this->name_, reason);
    }
    this->published_fault_state_ = fault_state;
  }
  const Problem warning = fault_state == FaultState::NONE ? this->problem() : Problem::NONE;
  this->publish_status_(this->status(), warning, this->has_problem(), force);
  this->save_();

  if (force)
    this->publish_selects_();
  if (force || this->relay() != this->published_relay_) {
    this->published_relay_ = this->relay();
#ifdef USE_SWITCH
    if (this->pump_switch_ != nullptr)
      this->pump_switch_->publish_state(this->relay());
#endif
  }
  if (force || this->running() != this->published_running_) {
    this->published_running_ = this->running();
#ifdef USE_BINARY_SENSOR
    if (this->running_binary_sensor_ != nullptr)
      this->running_binary_sensor_->publish_state(this->running());
#endif
  }
#ifdef USE_SENSOR
  // Whole minutes, so the sensor updates once a minute while the pump runs.
  const uint32_t runtime_s = this->runtime_today_s() / 60 * 60;
  if (this->runtime_today_sensor_ != nullptr && (force || runtime_s != this->published_runtime_s_)) {
    this->published_runtime_s_ = runtime_s;
    this->runtime_today_sensor_->publish_state(static_cast<float>(runtime_s) / 3600.0f);
  }
#endif
}

// ── Heater ───────────────────────────────────────────────────────────────────

#ifdef USE_POOL_CONTROL_HEATER
void Heater::setup_() {
  this->pref_ = global_preferences->make_preference<uint8_t>(this->preference_key_);
  uint8_t saved = 0;
  if (this->pref_.load(&saved)) {
    // Only the reasons a heater can latch; anything else is not ours
    const auto reason = static_cast<Problem>(saved);
    if (reason == Problem::HIGH_RETURN_TEMPERATURE || reason == Problem::MAX_HEATING_TIME ||
        reason == Problem::NOT_HEATING || reason == Problem::SENSOR_LOST) {
      this->restore_fault(reason);
      this->saved_fault_ = reason;
      // It has been reported before the restart: on_fault is for new ones
      this->published_fault_ = true;
    }
  }
  // Keep and timestamp every usable reading: a sensor that has stopped publishing them must
  // not be trusted. A reading that is not a number is passed over, so one failed read does
  // not stop the heater; a sensor that gives nothing else is lost after the timeout.
  this->temperature_sensor_->add_on_state_callback([this](float value) {
    if (std::isnan(value))
      return;
    this->temperature_ = value;
    this->temperature_seen_ms_ = millis_64();
    this->temperature_seen_ = true;
  });
  if (this->return_temperature_sensor_ != nullptr) {
    this->return_temperature_sensor_->add_on_state_callback([this](float value) {
      if (std::isnan(value))
        return;
      this->return_temperature_ = value;
      this->return_temperature_seen_ms_ = millis_64();
      this->return_temperature_seen_ = true;
    });
  }
  this->write_output_(false, true);
}

void Heater::dump_config_() {
  ESP_LOGCONFIG(TAG,
                "  Heater '%s':\n"
                "    Requires: %s\n"
                "    Settle Time: %" PRIu32 " ms\n"
                "    Cooldown Time: %" PRIu32 " ms\n"
                "    Minimum On Time: %" PRIu32 " ms\n"
                "    Minimum Off Time: %" PRIu32 " ms\n"
                "    Heat Deadband: %.2f°C\n"
                "    Heat Overrun: %.2f°C\n"
                "    Starts Pump: %s",
                this->name_, static_cast<Pump *>(this->upstream_)->get_name(), this->settle_time_ms_,
                this->cooldown_time_ms_, this->min_on_ms_, this->min_off_ms_, this->deadband_, this->overrun_,
                YESNO(this->start_pump_));
  if (this->return_temperature_sensor_ != nullptr) {
    ESP_LOGCONFIG(TAG,
                  "    Max Return Temperature: %.1f°C\n"
                  "    Ignition Timeout: %" PRIu32 " ms\n"
                  "    Min Temperature Rise: %.2f°C\n"
                  "    Not Heating Action: %s\n"
                  "    Return Sensor Lost Action: %s",
                  this->max_return_, this->ignition_timeout_ms_, this->min_rise_,
                  this->not_heating_fault_ ? "fault" : "warn", this->return_sensor_lost_fault_ ? "fault" : "warn");
  }
  if (this->max_heating_ms_ > 0)
    ESP_LOGCONFIG(TAG, "    Max Heating Time: %" PRIu32 " ms", this->max_heating_ms_);
#ifdef USE_BINARY_SENSOR
  if (this->feedback_sensor_ != nullptr)
    ESP_LOGCONFIG(TAG, "    Feedback Timeout: %" PRIu32 " ms", this->feedback_timeout_ms_);
#endif
}

void Heater::sample_(uint64_t now) {
  const bool stale = !this->temperature_seen_ || now - this->temperature_seen_ms_ > this->temperature_timeout_ms_;
  this->set_temperature(stale ? NAN : this->temperature_);
  if (this->return_temperature_sensor_ != nullptr) {
    const bool return_stale =
        !this->return_temperature_seen_ || now - this->return_temperature_seen_ms_ > this->temperature_timeout_ms_;
    this->set_return_temperature(return_stale ? NAN : this->return_temperature_);
  }
  this->set_feedback(this->feedback_signal_());
}

void Heater::command_reset_fault() {
  if (!this->has_fault())
    return;
  if (!this->reset_fault()) {
    ESP_LOGW(TAG, "'%s': fault not reset, its cause is still there", this->name_);
    return;
  }
  ESP_LOGI(TAG, "'%s': fault reset", this->name_);
  this->save_();
}

void Heater::save_() {
  const Problem fault = this->has_fault() ? this->problem() : Problem::NONE;
  if (fault == this->saved_fault_)
    return;
  this->saved_fault_ = fault;
  const auto saved = static_cast<uint8_t>(fault);
  this->pref_.save(&saved);
  // This changes only when a fault latches or is cleared, so write it through at once.
  global_preferences->sync();
}

void Heater::publish_(bool force) {
  const bool fault = this->has_fault();
  if (fault != this->published_fault_) {
    if (fault) {
      const char *reason = problem_to_string(this->problem());
      ESP_LOGE(TAG, "'%s' fault: %s, latched until reset", this->name_, reason);
      this->parent_->fault_callback_.call(this->name_, reason);
    }
    this->published_fault_ = fault;
  }
  this->publish_status_(this->status(), fault ? Problem::NONE : this->problem(), this->has_problem(), force);
  this->save_();
  this->update_callback_.call();
}
#endif  // USE_POOL_CONTROL_HEATER

// ── PoolControl ──────────────────────────────────────────────────────────────

void PoolControl::setup() {
  this->service_pref_ = global_preferences->make_preference<bool>(SERVICE_MODE_KEY);
  bool service = false;
  if (this->service_pref_.load(&service))
    this->set_service_mode(service);

  // Every relay is driven off here, before anything is decided.
  for (size_t i = 0; i < this->pump_count(); i++)
    this->pump_at_(i)->setup_();
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++)
    this->heater_at_(i)->setup_();
#endif

  this->set_interval(TICK_INTERVAL_MS, [this]() { this->tick_(); });
}

void PoolControl::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Pool Control:\n"
                "  Boot Delay: %" PRIu32 " ms\n"
                "  Service Mode: %s",
                this->boot_delay_ms_, ONOFF(this->service_mode()));
  for (size_t i = 0; i < this->pump_count(); i++)
    this->pump_at_(i)->dump_config_();
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++)
    this->heater_at_(i)->dump_config_();
#endif
}

void PoolControl::on_shutdown() {
  // An orderly restart or update: heaters first, then pumps from downstream to upstream.
  // There is no time left for a cooldown, so say so.
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++) {
    Heater *heater = this->heater_at_(i);
    if (heater->relay() || heater->cooling_down())
      ESP_LOGW(TAG, "'%s': shutting down without cooldown", heater->get_name());
    heater->write_output_(false, true);
  }
#endif
  for (size_t i = this->pump_count(); i-- > 0;)
    this->pump_at_(i)->write_output_(false, true);
}

void PoolControl::command_service_mode(bool service) {
  if (service != this->service_mode()) {
    ESP_LOGI(TAG, "Service mode %s", ONOFF(service));
    this->set_service_mode(service);
    this->service_pref_.save(&service);
    global_preferences->sync();
  }
#ifdef USE_SWITCH
  if (this->service_mode_switch_ != nullptr)
    this->service_mode_switch_->publish_state(service);
#endif
}

void PoolControl::command_stop_all() {
  ESP_LOGW(TAG, "Stop all");
  this->stop_all(millis_64());
  this->write_outputs_(true);
  this->publish_(true);
}

void PoolControl::write_outputs_(bool force) {
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++) {
    Heater *heater = this->heater_at_(i);
    if (!heater->relay())
      heater->write_output_(false, force);
  }
#endif
  for (size_t i = this->pump_count(); i-- > 0;) {
    Pump *pump = this->pump_at_(i);
    if (!pump->relay())
      pump->write_output_(false, force);
  }
  for (size_t i = 0; i < this->pump_count(); i++) {
    Pump *pump = this->pump_at_(i);
    if (pump->relay())
      pump->write_output_(true, force);
  }
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++) {
    Heater *heater = this->heater_at_(i);
    if (heater->relay())
      heater->write_output_(true, force);
  }
#endif
}

void PoolControl::publish_(bool force) {
  for (size_t i = 0; i < this->pump_count(); i++)
    this->pump_at_(i)->publish_(force);
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++)
    this->heater_at_(i)->publish_(force);
#endif
}

void PoolControl::tick_() {
  const uint64_t now = millis_64();

  ClockTime clock;
#ifdef USE_TIME
  if (this->time_ != nullptr) {
    const ESPTime time = this->time_->now();
    if (time.is_valid()) {
      clock.valid = true;
      clock.day_of_week = time.day_of_week;
      clock.minute_of_day = static_cast<uint16_t>(time.hour * 60 + time.minute);
      clock.day_of_year = time.day_of_year;
    }
  }
#endif

  bool interlocked = false;
#ifdef USE_BINARY_SENSOR
  for (auto *interlock : this->interlocks_) {
    if (!interlock->has_state() || interlock->state)
      interlocked = true;
  }
#endif
  for (size_t i = 0; i < this->pump_count(); i++) {
    Pump *pump = this->pump_at_(i);
    pump->set_interlock(interlocked || pump->interlocked_());
    pump->sample_(now);
  }
#ifdef USE_POOL_CONTROL_HEATER
  for (size_t i = 0; i < this->heater_count(); i++) {
    Heater *heater = this->heater_at_(i);
    heater->set_interlock(interlocked || heater->interlocked_());
    heater->sample_(now);
  }
#endif

  this->tick(now, clock);

  const bool reassert = ++this->ticks_since_reassert_ >= REASSERT_TICKS;
  if (reassert)
    this->ticks_since_reassert_ = 0;
  this->write_outputs_(reassert);

  const bool first = !this->published_;
  this->published_ = true;
  this->publish_(first);
#ifdef USE_SWITCH
  if (first && this->service_mode_switch_ != nullptr)
    this->service_mode_switch_->publish_state(this->service_mode());
#endif
}

}  // namespace esphome::pool_control
