#include "pool_core.h"

namespace esphome::pool_control {

const char *status_to_string(Status status) {
  switch (status) {
    case Status::OFF:
      return "Off";
    case Status::IDLE:
      return "Idle";
    case Status::MANUAL_OFF:
      return "Off (manual)";
    case Status::CLOCK_NOT_SET:
      return "Clock not set";
    case Status::STARTING_UP:
      return "Controller starting";
    case Status::SERVICE_MODE:
      return "Service mode";
    case Status::INTERLOCK:
      return "Interlock";
    case Status::MINIMUM_OFF_TIME:
      return "Minimum off time";
    case Status::WAITING_FOR_PUMP:
      return "Waiting for pump";
    case Status::STARTING:
      return "Starting";
    case Status::RUNNING_SCHEDULE:
      return "Running (schedule)";
    case Status::RUNNING_MANUAL:
      return "Running (manual)";
    case Status::RUNNING_TIMED:
      return "Running (timed)";
    case Status::RUNNING_DOWNSTREAM:
      return "Running (downstream demand)";
    case Status::RUNNING_RUN_ON:
      return "Running (run-on)";
    case Status::RUNNING_COOLDOWN:
      return "Running (heater cooldown)";
    case Status::RUNNING_MINIMUM_ON_TIME:
      return "Running (minimum on time)";
    case Status::WAITING_FOR_TEMPERATURE:
      return "Waiting for temperature";
    case Status::HEATING:
      return "Heating";
    case Status::COOLDOWN:
      return "Cooldown";
    case Status::WARNING_NO_FLOW:
      return "Warning: no flow";
    case Status::WARNING_NO_CURRENT:
      return "Warning: no current";
    case Status::WARNING_SENSOR_LOST:
      return "Warning: sensor lost";
    case Status::WARNING_UNEXPECTED_FLOW:
      return "Warning: flow while off";
    case Status::WARNING_UNEXPECTED_CURRENT:
      return "Warning: current while off";
    case Status::WARNING_NO_TEMPERATURE:
      return "Warning: no temperature";
    case Status::WARNING_NOT_HEATING:
      return "Warning: not heating";
    case Status::WARNING_RELAY_MISMATCH:
      return "Warning: relay state mismatch";
    case Status::FAULT_NO_FLOW_RETRY:
      return "Fault: no flow (will retry)";
    case Status::FAULT_NO_CURRENT_RETRY:
      return "Fault: no current (will retry)";
    case Status::FAULT_SENSOR_LOST_RETRY:
      return "Fault: sensor lost (will retry)";
    case Status::FAULT_NO_FLOW:
      return "Fault: no flow";
    case Status::FAULT_NO_CURRENT:
      return "Fault: no current";
    case Status::FAULT_SENSOR_LOST:
      return "Fault: sensor lost";
    case Status::FAULT_HIGH_RETURN_TEMPERATURE:
      return "Fault: return temperature too high";
    case Status::FAULT_MAX_HEATING_TIME:
      return "Fault: heated for too long";
    case Status::FAULT_NOT_HEATING:
      return "Fault: not heating";
  }
  return "Unknown";
}

const char *problem_to_string(Problem problem) {
  switch (problem) {
    case Problem::NONE:
      return "none";
    case Problem::NO_FLOW:
      return "no_flow";
    case Problem::NO_CURRENT:
      return "no_current";
    case Problem::SENSOR_LOST:
      return "sensor_lost";
    case Problem::UNEXPECTED_FLOW:
      return "unexpected_flow";
    case Problem::UNEXPECTED_CURRENT:
      return "unexpected_current";
    case Problem::NO_TEMPERATURE:
      return "no_temperature";
    case Problem::HIGH_RETURN_TEMPERATURE:
      return "high_return_temperature";
    case Problem::MAX_HEATING_TIME:
      return "max_heating_time";
    case Problem::NOT_HEATING:
      return "not_heating";
    case Problem::RELAY_MISMATCH:
      return "relay_mismatch";
  }
  return "unknown";
}

static Status warning_status(Problem problem) {
  switch (problem) {
    case Problem::NO_CURRENT:
      return Status::WARNING_NO_CURRENT;
    case Problem::SENSOR_LOST:
      return Status::WARNING_SENSOR_LOST;
    case Problem::UNEXPECTED_FLOW:
      return Status::WARNING_UNEXPECTED_FLOW;
    case Problem::UNEXPECTED_CURRENT:
      return Status::WARNING_UNEXPECTED_CURRENT;
    case Problem::NO_TEMPERATURE:
      return Status::WARNING_NO_TEMPERATURE;
    case Problem::NOT_HEATING:
      return Status::WARNING_NOT_HEATING;
    case Problem::RELAY_MISMATCH:
      return Status::WARNING_RELAY_MISMATCH;
    default:
      return Status::WARNING_NO_FLOW;
  }
}

static Status fault_status(Problem reason, FaultState state) {
  const bool retry = state == FaultState::RETRY_WAIT;
  switch (reason) {
    case Problem::NO_CURRENT:
      return retry ? Status::FAULT_NO_CURRENT_RETRY : Status::FAULT_NO_CURRENT;
    case Problem::SENSOR_LOST:
      return retry ? Status::FAULT_SENSOR_LOST_RETRY : Status::FAULT_SENSOR_LOST;
    case Problem::HIGH_RETURN_TEMPERATURE:
      return Status::FAULT_HIGH_RETURN_TEMPERATURE;
    case Problem::MAX_HEATING_TIME:
      return Status::FAULT_MAX_HEATING_TIME;
    case Problem::NOT_HEATING:
      return Status::FAULT_NOT_HEATING;
    default:
      return retry ? Status::FAULT_NO_FLOW_RETRY : Status::FAULT_NO_FLOW;
  }
}

// ── DeviceCore ───────────────────────────────────────────────────────────────

void DeviceCore::switch_relay_(bool on, uint64_t now) {
  if (this->relay_ == on)
    return;
  this->relay_ = on;
  this->relay_changed_ms_ = now;
}

void DeviceCore::check_feedback_(uint64_t now, bool other_problem) {
  const bool differs = this->feedback_ != Signal::UNKNOWN && (this->feedback_ == Signal::ON) != this->relay_;
  if (!differs) {
    this->mismatch_tracking_ = false;
    this->mismatch_ = false;
    return;
  }
  if (!this->mismatch_tracking_) {
    this->mismatch_tracking_ = true;
    this->mismatch_since_ms_ = now;
  }
  this->mismatch_ = now - this->mismatch_since_ms_ >= this->feedback_timeout_ms_;
  if (this->mismatch_ && !other_problem)
    this->status_ = Status::WARNING_RELAY_MISMATCH;
}

// ── PumpCore: configuration and commands ─────────────────────────────────────

void PumpCore::add_window(uint8_t schedule, uint16_t start, uint16_t end, uint8_t minutes_per_hour, uint8_t days) {
  if (this->window_count_ >= this->windows_.size())
    return;
  this->windows_[this->window_count_++] = {start, end, minutes_per_hour, days, schedule};
}

bool PumpCore::schedule_demand(const ClockTime &clock) const {
  if (this->active_schedule_ >= this->schedule_count_)
    return false;
  const uint8_t day_bit = static_cast<uint8_t>(1U << ((clock.day_of_week + 6U) % 7U));
  // Minute within the hour, as the duty cycle sees it after the offset
  const uint8_t minute = static_cast<uint8_t>((clock.minute_of_day % 60U + 60U - this->schedule_offset_ % 60U) % 60U);
  for (uint8_t i = 0; i < this->window_count_; i++) {
    const ScheduleWindow &window = this->windows_[i];
    if (window.schedule != this->active_schedule_ || (window.days & day_bit) == 0)
      continue;
    if (clock.minute_of_day < window.start || clock.minute_of_day >= window.end)
      continue;
    if (minute < window.minutes_per_hour)
      return true;
  }
  return false;
}

void PumpCore::set_mode(PumpMode mode) {
  if (mode == this->mode_)
    return;
  this->mode_ = mode;
  this->override_ = Override::NONE;
  this->timed_ = false;
  if (mode == PumpMode::OFF)
    this->reset_fault();
}

void PumpCore::set_active_schedule(uint8_t index) {
  if (index < this->schedule_count_)
    this->active_schedule_ = index;
}

void PumpCore::manual(bool on) {
  // Off means off: the switch cannot start a pump whose mode is Off.
  if (this->mode_ == PumpMode::OFF)
    return;
  this->override_ = on ? Override::ON : Override::OFF;
  this->override_anchor_ = this->schedule_wants_;
  if (!on)
    this->timed_ = false;
}

void PumpCore::run_for(uint32_t ms, uint64_t now) {
  if (this->mode_ == PumpMode::OFF)
    return;
  this->timed_ = true;
  this->timed_ms_ = ms;
  // Until the relay turns on this is the deadline for starting; decide_() then replaces it
  // with the end of the run. A pump that is already on starts counting now.
  this->timed_until_ms_ = now + ms;
  this->timed_counting_ = this->relay_;
  if (this->override_ == Override::OFF)
    this->override_ = Override::NONE;
}

bool PumpCore::fault_present_() const {
  return this->fault_reason_ == Problem::SENSOR_LOST && this->running_proof() == RunningProof::CURRENT &&
         this->current_ == Signal::UNKNOWN;
}

bool PumpCore::reset_fault() {
  if (this->fault_present_())
    return false;
  this->fault_state_ = FaultState::NONE;
  this->fault_reason_ = Problem::NONE;
  this->retries_ = 0;
  return true;
}

bool PumpCore::restore_fault(Problem reason, FaultState state, uint8_t retries, uint64_t now) {
  // Only what fault_() can have left behind; anything else was not saved by this pump
  if (reason != Problem::NO_FLOW && reason != Problem::NO_CURRENT && reason != Problem::SENSOR_LOST)
    return false;
  if (state != FaultState::RETRY_WAIT && state != FaultState::LATCHED)
    return false;
  this->fault_state_ = state;
  this->fault_reason_ = reason;
  this->retries_ = retries < this->max_retries_ ? retries : this->max_retries_;
  this->fault_since_ms_ = now;
  return true;
}

RunningProof PumpCore::running_proof() const {
  if (this->has_flow_)
    return RunningProof::FLOW;
  return this->has_current_ ? RunningProof::CURRENT : RunningProof::RELAY;
}

Problem PumpCore::problem() const {
  if (this->fault_state_ != FaultState::NONE)
    return this->fault_reason_;
  if (this->warning_ != Problem::NONE)
    return this->warning_;
  return this->mismatch_ ? Problem::RELAY_MISMATCH : Problem::NONE;
}

// ── PumpCore: the tick ───────────────────────────────────────────────────────

/// First pass, downstream devices before upstream: work out what this pump wants and pass
/// its demand and its hold on to the pump it requires.
void PumpCore::gather_(uint64_t now, const ClockTime &clock, bool service, bool booting) {
  this->clock_valid_ = clock.valid;
  this->schedule_wants_ = clock.valid && this->schedule_demand(clock);
  if (this->override_ != Override::NONE && this->schedule_wants_ != this->override_anchor_)
    this->override_ = Override::NONE;
  if (this->timed_ && now >= this->timed_until_ms_)
    this->timed_ = false;
  if (this->run_on_ && now >= this->run_on_until_ms_)
    this->run_on_ = false;
  // A retry that is known to fail is not made: it waits for the cause to go away.
  if (this->fault_state_ == FaultState::RETRY_WAIT && now - this->fault_since_ms_ >= this->retry_delay_ms_ &&
      !this->fault_present_()) {
    this->fault_state_ = FaultState::NONE;
    this->fault_reason_ = Problem::NONE;
    this->retries_++;
  }

  this->own_demand_ =
      this->mode_ == PumpMode::ON ||
      (this->mode_ == PumpMode::AUTO && (this->schedule_wants_ || this->override_ == Override::ON || this->timed_));
  this->soft_ = this->mode_ == PumpMode::OFF || this->override_ == Override::OFF;

  this->hard_ = true;
  if (booting) {
    this->hard_status_ = Status::STARTING_UP;
  } else if (service) {
    this->hard_status_ = Status::SERVICE_MODE;
  } else if (this->interlock_) {
    this->hard_status_ = Status::INTERLOCK;
  } else if (this->fault_state_ != FaultState::NONE) {
    this->hard_status_ = fault_status(this->fault_reason_, this->fault_state_);
  } else {
    this->hard_ = false;
  }

  this->wants_ = this->own_demand_ || this->child_wants_;
  if (this->upstream_ != nullptr) {
    if (this->wants_ && !this->soft_ && !this->hard_)
      this->upstream_->child_wants_ = true;
    if (this->relay_ || this->run_on_)
      this->upstream_->hold_pump_ = true;
  }
}

Status PumpCore::running_status_() const {
  if (this->mode_ == PumpMode::ON || this->override_ == Override::ON)
    return Status::RUNNING_MANUAL;
  if (this->timed_)
    return Status::RUNNING_TIMED;
  return this->schedule_wants_ ? Status::RUNNING_SCHEDULE : Status::RUNNING_DOWNSTREAM;
}

/// Second pass, upstream pumps before downstream: decide the relay.
void PumpCore::decide_(uint64_t now) {
  const PumpCore *up = this->upstream_;
  const bool up_active = up == nullptr || up->active_;
  const bool up_running = up == nullptr || up->running_;
  const bool up_ready = up == nullptr || (up->running_ && up->running_for(now) >= this->lead_time_ms_);

  bool target = false;
  Status status;
  this->active_ = false;
  if (this->hard_) {
    status = this->hard_status_;
  } else if ((this->relay_ && !up_running) || (this->wants_ && !this->soft_ && !up_active)) {
    // The upstream pump stopped running underneath this one, or is not allowed to start
    status = Status::WAITING_FOR_PUMP;
  } else if (this->wants_ && !this->soft_) {
    this->active_ = true;
    status = this->running_status_();
    // A pump that is already on stays on; one that is off must wait its turn
    if (!this->relay_ && !up_ready) {
      status = Status::WAITING_FOR_PUMP;
    } else if (!this->relay_ && this->relay_age_(now) < this->min_off_ms_) {
      status = Status::MINIMUM_OFF_TIME;
    } else {
      target = true;
    }
  } else if (this->soft_) {
    status = this->mode_ == PumpMode::OFF ? Status::OFF : Status::MANUAL_OFF;
  } else {
    const bool needs_clock = this->mode_ == PumpMode::AUTO && this->schedule_count_ > 0 && !this->clock_valid_;
    status = needs_clock ? Status::CLOCK_NOT_SET : Status::IDLE;
  }

  // Nothing asks for this pump any more, but it may have to stay on a little longer.
  if (!target && !this->hard_ && this->relay_ && up_running) {
    if (this->hold_heater_) {
      target = true;
      status = Status::RUNNING_COOLDOWN;
    } else if (this->hold_pump_) {
      target = true;
      status = Status::RUNNING_RUN_ON;
    } else if (!this->soft_ && up_active && this->relay_age_(now) < this->min_on_ms_) {
      target = true;
      status = Status::RUNNING_MINIMUM_ON_TIME;
    }
  }

  if (target && !this->relay_) {
    this->switch_relay_(true, now);
    if (this->timed_ && !this->timed_counting_) {
      this->timed_counting_ = true;
      this->timed_until_ms_ = now + this->timed_ms_;
    }
    this->running_ = false;
    this->proof_absent_ = false;
    this->tripped_ = false;
    this->dry_tracking_ = false;
    this->idle_tracking_ = false;
    this->warning_ = Problem::NONE;
  } else if (!target && this->relay_) {
    this->stop_(now);
  }
  this->status_ = status;
}

void PumpCore::stop_(uint64_t now) {
  this->switch_relay_(false, now);
  this->running_ = false;
  this->tripped_ = false;
  this->dry_tracking_ = false;
  this->warning_ = Problem::NONE;
  // Whatever stopped this pump, the pump it requires stays on for the run-on time.
  this->run_on_ = true;
  this->run_on_until_ms_ = now + this->run_on_time_ms_;
}

bool PumpCore::dry_() const {
  return this->has_flow_ && this->has_current_ && this->flow_ != Signal::ON && this->current_ == Signal::ON;
}

void PumpCore::fault_(Problem reason, uint64_t now) {
  this->stop_(now);
  this->fault_reason_ = reason;
  this->fault_since_ms_ = now;
  this->fault_state_ = this->retries_ < this->max_retries_ ? FaultState::RETRY_WAIT : FaultState::LATCHED;
}

/// The pump is switched on but has not proven it is running, or has stopped proving it.
void PumpCore::not_running_(uint64_t now) {
  this->tripped_ = true;
  Problem reason = Problem::NO_FLOW;
  if (this->running_proof() == RunningProof::CURRENT)
    reason = this->current_ == Signal::UNKNOWN ? Problem::SENSOR_LOST : Problem::NO_CURRENT;
  // A motor that draws current without moving water is running dry: always a fault.
  if (this->dry_() || this->not_running_action_ == NotRunningAction::FAULT) {
    this->fault_(reason, now);
  } else {
    this->warning_ = reason;
  }
}

/// Update the running state from the best evidence there is, and act when it is missing.
void PumpCore::prove_(uint64_t now) {
  if (!this->relay_) {
    this->running_ = false;
    Problem unexpected = Problem::NONE;
    if (this->fault_state_ == FaultState::NONE) {
      // Water coasts on after the motor stops, so each has its own time to settle
      const uint64_t age = this->relay_age_(now);
      if (this->has_flow_ && this->flow_ == Signal::ON && age >= this->unexpected_flow_timeout_ms_) {
        unexpected = Problem::UNEXPECTED_FLOW;
      } else if (this->has_current_ && this->current_ == Signal::ON && age >= this->unexpected_current_timeout_ms_) {
        unexpected = Problem::UNEXPECTED_CURRENT;
      }
    }
    this->warning_ = unexpected;
    if (unexpected != Problem::NONE && !this->hard_)
      this->status_ = warning_status(unexpected);
    return;
  }

  const RunningProof proof = this->running_proof();
  const bool proven = proof == RunningProof::RELAY ||
                      (proof == RunningProof::FLOW ? this->flow_ == Signal::ON : this->current_ == Signal::ON);
  if (proven) {
    if (!this->running_) {
      this->running_ = true;
      this->running_since_ms_ = now;
    }
    this->proof_absent_ = false;
    this->tripped_ = false;
    this->dry_tracking_ = false;
    // Water flows, but a current sensor that is not the proof reads nothing: a flow switch
    // that is stuck on, or a sensor that measures nothing. Only a warning; a sensor that
    // has stopped publishing says nothing either way.
    Problem warning = Problem::NONE;
    if (proof == RunningProof::FLOW && this->has_current_ && this->current_ == Signal::OFF) {
      if (!this->idle_tracking_) {
        this->idle_tracking_ = true;
        this->idle_since_ms_ = now;
      }
      if (this->relay_age_(now) >= this->prime_timeout_ms_ && now - this->idle_since_ms_ >= this->loss_timeout_ms_)
        warning = Problem::NO_CURRENT;
    } else {
      this->idle_tracking_ = false;
    }
    this->warning_ = warning;
    // A run this long means the earlier failures are over.
    if (this->retries_ > 0 && now - this->running_since_ms_ >= this->retry_delay_ms_)
      this->retries_ = 0;
  } else {
    this->idle_tracking_ = false;
    if (!this->proof_absent_) {
      this->proof_absent_ = true;
      this->proof_absent_since_ms_ = now;
    }
    if (this->running_) {
      if (now - this->proof_absent_since_ms_ >= this->loss_timeout_ms_) {
        this->running_ = false;
        this->not_running_(now);
      }
    } else if (!this->tripped_) {
      if (this->relay_age_(now) >= this->prime_timeout_ms_)
        this->not_running_(now);
    } else if (this->dry_()) {
      // Already warned about no flow, relay still on, and now the motor draws current.
      if (!this->dry_tracking_) {
        this->dry_tracking_ = true;
        this->dry_since_ms_ = now;
      } else if (now - this->dry_since_ms_ >= this->loss_timeout_ms_) {
        this->fault_(Problem::NO_FLOW, now);
      }
    } else {
      this->dry_tracking_ = false;
    }
  }

  if (!this->relay_) {
    this->status_ = fault_status(this->fault_reason_, this->fault_state_);
  } else if (this->warning_ != Problem::NONE) {
    this->status_ = warning_status(this->warning_);
  } else if (!this->running_) {
    this->status_ = Status::STARTING;
  }
}

void PumpCore::account_(uint64_t elapsed, const ClockTime &clock) {
  // The time since the last tick belongs to the day that tick was in.
  if (this->running_)
    this->runtime_today_ms_ += elapsed;
  if (clock.valid && (!this->runtime_day_set_ || this->runtime_day_ != clock.day_of_year)) {
    if (this->runtime_day_set_)
      this->runtime_today_ms_ = 0;
    this->runtime_day_ = clock.day_of_year;
    this->runtime_day_set_ = true;
  }
}

// ── HeaterCore ───────────────────────────────────────────────────────────────

bool HeaterCore::pump_settled_(uint64_t now) const {
  return this->upstream_ != nullptr && this->upstream_->running_ &&
         this->upstream_->running_for(now) >= this->settle_time_ms_;
}

void HeaterCore::set_heat(bool heat) {
  if (this->heat_ && !heat)
    this->reset_fault();
  this->heat_ = heat;
}

bool HeaterCore::return_blind_() const {
  return this->has_return_ && this->return_sensor_lost_fault_ && std::isnan(this->return_in_);
}

bool HeaterCore::fault_present_() const {
  if (this->fault_reason_ == Problem::SENSOR_LOST)
    return this->return_blind_();
  if (this->fault_reason_ == Problem::HIGH_RETURN_TEMPERATURE)
    return this->has_return_ && !std::isnan(this->max_return_) && this->return_in_ > this->max_return_;
  return false;
}

bool HeaterCore::restore_fault(Problem reason) {
  // Only the reasons a heater latches; anything else was not saved by this heater
  if (reason != Problem::HIGH_RETURN_TEMPERATURE && reason != Problem::MAX_HEATING_TIME &&
      reason != Problem::NOT_HEATING && reason != Problem::SENSOR_LOST) {
    return false;
  }
  this->fault_reason_ = reason;
  return true;
}

bool HeaterCore::reset_fault() {
  if (this->fault_present_())
    return false;
  this->fault_reason_ = Problem::NONE;
  return true;
}

Problem HeaterCore::problem() const {
  if (this->fault_reason_ != Problem::NONE)
    return this->fault_reason_;
  if (this->problem_ != Problem::NONE)
    return this->problem_;
  if (this->firing_warning_now_ != Problem::NONE)
    return this->firing_warning_now_;
  return this->mismatch_ ? Problem::RELAY_MISMATCH : Problem::NONE;
}

bool HeaterCore::not_heating_(uint64_t now) const {
  // Out of gas, the heater's own lockout, a pressure switch that is open, ...
  return this->has_return_ && this->relay_age_(now) >= this->ignition_timeout_ms_ && !std::isnan(this->return_in_) &&
         !std::isnan(this->temperature_in_) && this->return_in_ - this->temperature_in_ < this->min_rise_;
}

Problem HeaterCore::firing_fault_(uint64_t now) const {
  if (this->has_return_ && !std::isnan(this->max_return_) && this->return_in_ > this->max_return_)
    return Problem::HIGH_RETURN_TEMPERATURE;
  // Without the reading neither the limit above nor the not-heating check below can see anything
  if (this->return_blind_())
    return Problem::SENSOR_LOST;
  if (this->max_heating_ms_ > 0 && this->relay_age_(now) >= this->max_heating_ms_)
    return Problem::MAX_HEATING_TIME;
  if (this->not_heating_fault_ && this->not_heating_(now))
    return Problem::NOT_HEATING;
  return Problem::NONE;
}

Problem HeaterCore::firing_warning_(uint64_t now) const {
  if (!this->has_return_)
    return Problem::NONE;
  // Without the reading the return temperature limit protects nothing
  if (std::isnan(this->return_in_))
    return Problem::SENSOR_LOST;
  return this->not_heating_(now) ? Problem::NOT_HEATING : Problem::NONE;
}

/// First pass: run the thermostat and pass demand and cooldown hold on to the pump.
void HeaterCore::gather_(uint64_t now, bool service, bool booting) {
  if (this->cooldown_ && now >= this->cooldown_until_ms_)
    this->cooldown_ = false;

  const bool valid = !std::isnan(this->temperature_in_);
  // Unless the sensor reads correctly without circulation, the reading means nothing until
  // the pump has moved pool water past it.
  const bool observable = this->start_pump_ || this->pump_settled_(now);
  if (valid && observable)
    this->current_ = this->temperature_in_;

  this->problem_ = Problem::NONE;
  if (!this->heat_ || !observable) {
    this->calling_ = false;
  } else if (!valid) {
    this->calling_ = false;
    this->problem_ = Problem::NO_TEMPERATURE;
  } else if (this->calling_) {
    if (this->current_ >= this->target_ + this->overrun_)
      this->calling_ = false;
  } else if (this->current_ <= this->target_ - this->deadband_) {
    this->calling_ = true;
  }

  this->hard_ = true;
  if (booting) {
    this->hard_status_ = Status::STARTING_UP;
  } else if (service) {
    this->hard_status_ = Status::SERVICE_MODE;
  } else if (this->interlock_) {
    this->hard_status_ = Status::INTERLOCK;
  } else if (this->fault_reason_ != Problem::NONE) {
    this->hard_status_ = fault_status(this->fault_reason_, FaultState::LATCHED);
  } else {
    this->hard_ = false;
  }

  if (this->upstream_ != nullptr) {
    if (this->start_pump_ && this->calling_ && !this->hard_)
      this->upstream_->child_wants_ = true;
    if (this->relay_ || this->cooldown_)
      this->upstream_->hold_heater_ = true;
  }
}

/// Second pass, after every pump: decide the relay.
void HeaterCore::decide_(uint64_t now) {
  const PumpCore *up = this->upstream_;
  // The pump must be running because something asked for it, not merely finishing a run-on.
  const bool pump_ok = up != nullptr && up->active_ && up->running_;
  const bool settled = pump_ok && this->pump_settled_(now);
  const bool no_temperature = this->problem_ == Problem::NO_TEMPERATURE;
  // A heater that calls for the pump itself is not waiting for it when it wants no heat.
  const bool idle_without_pump = this->start_pump_ && !this->calling_ && !this->relay_;
  // A heater that was firing until now is checked before anything else: a fault stops it here.
  if (this->relay_ && !this->hard_) {
    const Problem fault = this->firing_fault_(now);
    if (fault != Problem::NONE) {
      this->fault_reason_ = fault;
      this->hard_ = true;
      this->hard_status_ = fault_status(fault, FaultState::LATCHED);
    }
  }
  bool target = false;
  bool blind = false;
  Status status;
  if (this->hard_) {
    status = this->hard_status_;
  } else if (!this->heat_) {
    status = Status::OFF;
  } else if (no_temperature && (this->start_pump_ || settled)) {
    // Without start_pump a missing reading is expected until the pump has settled
    status = Status::WARNING_NO_TEMPERATURE;
  } else if (!idle_without_pump && !pump_ok) {
    status = Status::WAITING_FOR_PUMP;
  } else if (!idle_without_pump && !settled) {
    status = Status::WAITING_FOR_TEMPERATURE;
  } else if (this->calling_ && !this->relay_ && this->return_blind_()) {
    // Firing would only end in a fault: wait for the reading, without latching anything
    blind = true;
    status = Status::WARNING_SENSOR_LOST;
  } else if (this->calling_) {
    if (this->relay_ || this->relay_age_(now) >= this->min_off_ms_) {
      target = true;
      status = Status::HEATING;
    } else {
      status = Status::MINIMUM_OFF_TIME;
    }
  } else if (this->relay_ && this->relay_age_(now) < this->min_on_ms_) {
    // At temperature, but too soon after firing to stop
    target = true;
    status = Status::HEATING;
  } else {
    status = Status::IDLE;
  }

  if (target != this->relay_) {
    this->switch_relay_(target, now);
    if (!target) {
      this->cooldown_ = true;
      this->cooldown_until_ms_ = now + this->cooldown_time_ms_;
    }
  }
  if (this->cooldown_ && !this->hard_ &&
      (status == Status::OFF || status == Status::IDLE || status == Status::WAITING_FOR_PUMP))
    status = Status::COOLDOWN;
  this->firing_warning_now_ = this->relay_ ? this->firing_warning_(now) : Problem::NONE;
  if (this->firing_warning_now_ != Problem::NONE)
    status = warning_status(this->firing_warning_now_);
  if (blind)
    this->firing_warning_now_ = Problem::SENSOR_LOST;
  this->status_ = status;
}

// ── PoolCore ─────────────────────────────────────────────────────────────────

void PoolCore::add_pump(PumpCore *pump) {
  if (this->pump_count_ < this->pumps_.size())
    this->pumps_[this->pump_count_++] = pump;
}

void PoolCore::add_heater(HeaterCore *heater) {
  if (this->heater_count_ < this->heaters_.size())
    this->heaters_[this->heater_count_++] = heater;
}

void PoolCore::tick(uint64_t now, const ClockTime &clock) {
  if (!this->started_) {
    this->started_ = true;
    this->boot_ms_ = now;
    this->last_tick_ms_ = now;
    // Count minimum off-times from boot: what the relays did before it is unknown.
    for (uint8_t i = 0; i < this->pump_count_; i++)
      this->pumps_[i]->relay_changed_ms_ = now;
    for (uint8_t i = 0; i < this->heater_count_; i++)
      this->heaters_[i]->relay_changed_ms_ = now;
  }
  if (this->booting_ && now - this->boot_ms_ >= this->boot_delay_ms_)
    this->booting_ = false;
  const uint64_t elapsed = now - this->last_tick_ms_;
  this->last_tick_ms_ = now;

  for (uint8_t i = 0; i < this->pump_count_; i++) {
    PumpCore *pump = this->pumps_[i];
    pump->child_wants_ = false;
    pump->hold_pump_ = false;
    pump->hold_heater_ = false;
  }
  // Demand flows from downstream to upstream...
  for (uint8_t i = 0; i < this->heater_count_; i++)
    this->heaters_[i]->gather_(now, this->service_, this->booting_);
  for (uint8_t i = this->pump_count_; i-- > 0;)
    this->pumps_[i]->gather_(now, clock, this->service_, this->booting_);
  // ...and permission to run from upstream to downstream.
  for (uint8_t i = 0; i < this->pump_count_; i++) {
    PumpCore *pump = this->pumps_[i];
    // The time since the last tick was spent in the state that tick left behind.
    pump->account_(elapsed, clock);
    pump->decide_(now);
    pump->prove_(now);
    pump->check_feedback_(now, pump->fault_state_ != FaultState::NONE || pump->warning_ != Problem::NONE);
  }
  for (uint8_t i = 0; i < this->heater_count_; i++) {
    HeaterCore *heater = this->heaters_[i];
    heater->decide_(now);
    heater->check_feedback_(now, heater->fault_reason_ != Problem::NONE || heater->problem_ != Problem::NONE ||
                                     heater->firing_warning_now_ != Problem::NONE);
  }
}

void PoolCore::stop_all(uint64_t now) {
  for (uint8_t i = 0; i < this->heater_count_; i++) {
    HeaterCore *heater = this->heaters_[i];
    heater->set_heat(false);
    heater->calling_ = false;
    heater->firing_warning_now_ = Problem::NONE;
    heater->cooldown_ = false;
    heater->switch_relay_(false, now);
    heater->status_ = Status::OFF;
  }
  for (uint8_t i = 0; i < this->pump_count_; i++) {
    PumpCore *pump = this->pumps_[i];
    pump->set_mode(PumpMode::OFF);
    pump->switch_relay_(false, now);
    pump->running_ = false;
    pump->run_on_ = false;
    pump->tripped_ = false;
    pump->warning_ = Problem::NONE;
    pump->status_ = Status::OFF;
  }
}

}  // namespace esphome::pool_control
