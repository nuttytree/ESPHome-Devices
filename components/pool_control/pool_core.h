#pragma once

// The control logic of pool_control. Nothing in this file or in pool_core.cpp touches hardware
// or includes an ESPHome header other than the generated defines, so all of it is unit tested
// on a desktop (see tests/components/pool_control).
//
// Time is a 64-bit millisecond count that never wraps. Sensors are sampled by the caller and
// passed in; relays are read back by the caller after each tick.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#if __has_include("esphome/core/defines.h")
#include "esphome/core/defines.h"
#endif

// Set by code generation. The defaults only apply to the unit tests.
#ifndef POOL_CONTROL_PUMP_COUNT
#define POOL_CONTROL_PUMP_COUNT 4
#endif
#ifndef POOL_CONTROL_HEATER_COUNT
#define POOL_CONTROL_HEATER_COUNT 2
#endif
#ifndef POOL_CONTROL_MAX_WINDOWS
#define POOL_CONTROL_MAX_WINDOWS 8
#endif

namespace esphome::pool_control {

class PoolCore;
class PumpCore;

enum class PumpMode : uint8_t { OFF, AUTO, ON };

/// A temporary manual command from the pump switch. It ends at the next schedule transition.
enum class Override : uint8_t { NONE, ON, OFF };

/// What to do when a pump that is switched on does not prove it is running.
enum class NotRunningAction : uint8_t { WARN, FAULT };

/// The evidence a pump's running state is taken from, best first.
enum class RunningProof : uint8_t { FLOW, CURRENT, RELAY };

/// A sensor reading. UNKNOWN means the sensor has no value or has stopped publishing.
enum class Signal : uint8_t { UNKNOWN, OFF, ON };

enum class FaultState : uint8_t { NONE, RETRY_WAIT, LATCHED };

enum class Problem : uint8_t {
  NONE,
  NO_FLOW,
  NO_CURRENT,
  SENSOR_LOST,
  UNEXPECTED_FLOW,
  UNEXPECTED_CURRENT,
  NO_TEMPERATURE,
  // New values go at the end: a latched fault is saved as its number.
  HIGH_RETURN_TEMPERATURE,
  MAX_HEATING_TIME,
  NOT_HEATING,
  RELAY_MISMATCH,
};

/// The single reason a pump or heater is in the state it is in.
enum class Status : uint8_t {
  OFF,
  IDLE,
  MANUAL_OFF,
  CLOCK_NOT_SET,
  STARTING_UP,
  SERVICE_MODE,
  INTERLOCK,
  MINIMUM_OFF_TIME,
  WAITING_FOR_PUMP,
  STARTING,
  RUNNING_SCHEDULE,
  RUNNING_MANUAL,
  RUNNING_TIMED,
  RUNNING_DOWNSTREAM,
  RUNNING_RUN_ON,
  RUNNING_COOLDOWN,
  RUNNING_MINIMUM_ON_TIME,
  WAITING_FOR_TEMPERATURE,
  HEATING,
  COOLDOWN,
  WARNING_NO_FLOW,
  WARNING_NO_CURRENT,
  WARNING_SENSOR_LOST,
  WARNING_UNEXPECTED_FLOW,
  WARNING_UNEXPECTED_CURRENT,
  WARNING_NO_TEMPERATURE,
  WARNING_NOT_HEATING,
  WARNING_RELAY_MISMATCH,
  FAULT_NO_FLOW_RETRY,
  FAULT_NO_CURRENT_RETRY,
  FAULT_SENSOR_LOST_RETRY,
  FAULT_NO_FLOW,
  FAULT_NO_CURRENT,
  FAULT_SENSOR_LOST,
  FAULT_HIGH_RETURN_TEMPERATURE,
  FAULT_MAX_HEATING_TIME,
  FAULT_NOT_HEATING,
};

const char *status_to_string(Status status);
const char *problem_to_string(Problem problem);

/// Local wall-clock time, reduced to what schedules and daily counters need.
struct ClockTime {
  bool valid{false};
  uint8_t day_of_week{1};     ///< 1 = Sunday ... 7 = Saturday
  uint16_t minute_of_day{0};  ///< 0 ... 1439
  uint16_t day_of_year{0};
};

/// One window of a schedule. The pump runs for the first minutes_per_hour minutes of each
/// clock hour between start and end, shifted by the pump's schedule offset.
struct ScheduleWindow {
  uint16_t start;            ///< Minutes since midnight
  uint16_t end;              ///< Minutes since midnight, exclusive; 1440 is 24:00
  uint8_t minutes_per_hour;  ///< 1 ... 60
  uint8_t days;              ///< Bit 0 = Sunday ... bit 6 = Saturday
  uint8_t schedule;          ///< Index of the schedule this window belongs to
};

static constexpr uint8_t EVERY_DAY = 0x7F;

/// What pumps and heaters have in common: a relay, an optional upstream pump and cycle limits.
class DeviceCore {
 public:
  void set_upstream(PumpCore *upstream) { this->upstream_ = upstream; }
  void set_min_on_time(uint32_t ms) { this->min_on_ms_ = ms; }
  void set_min_off_time(uint32_t ms) { this->min_off_ms_ = ms; }
  void set_feedback_timeout(uint32_t ms) { this->feedback_timeout_ms_ = ms; }
  /// True while any interlock of this device is active. Sampled by the caller before a tick.
  void set_interlock(bool active) { this->interlock_ = active; }
  /// What a feedback input (a contactor auxiliary contact, a read-back) says the relay is doing.
  /// Sampled by the caller before a tick; leave it UNKNOWN when there is no such input.
  void set_feedback(Signal feedback) { this->feedback_ = feedback; }

  PumpCore *upstream() const { return this->upstream_; }
  /// The state the relay should be in.
  bool relay() const { return this->relay_; }
  Status status() const { return this->status_; }
  /// True once the feedback input has disagreed with the relay for the feedback timeout.
  bool relay_mismatch() const { return this->mismatch_; }

 protected:
  friend class PoolCore;

  void switch_relay_(bool on, uint64_t now);
  /// Last step of a tick: compare the feedback input with the relay. The mismatch is shown as
  /// the status only when the device has no other problem to show.
  void check_feedback_(uint64_t now, bool other_problem);
  uint64_t relay_age_(uint64_t now) const { return now - this->relay_changed_ms_; }

  PumpCore *upstream_{nullptr};
  uint64_t relay_changed_ms_{0};
  uint64_t mismatch_since_ms_{0};
  uint32_t min_on_ms_{0};
  uint32_t min_off_ms_{0};
  uint32_t feedback_timeout_ms_{5000};
  Status status_{Status::STARTING_UP};
  Signal feedback_{Signal::UNKNOWN};
  bool relay_{false};
  bool interlock_{false};
  bool mismatch_tracking_{false};
  bool mismatch_{false};
};

class PumpCore : public DeviceCore {
 public:
  PumpCore() { this->min_off_ms_ = 60000; }

  // Configuration
  void set_lead_time(uint32_t ms) { this->lead_time_ms_ = ms; }
  void set_run_on_time(uint32_t ms) { this->run_on_time_ms_ = ms; }
  void set_prime_timeout(uint32_t ms) { this->prime_timeout_ms_ = ms; }
  void set_loss_timeout(uint32_t ms) { this->loss_timeout_ms_ = ms; }
  void set_retry_delay(uint32_t ms) { this->retry_delay_ms_ = ms; }
  /// How long water may keep flowing after the relay opens before it is a warning.
  void set_unexpected_flow_timeout(uint32_t ms) { this->unexpected_flow_timeout_ms_ = ms; }
  /// How long the motor may keep drawing current after the relay opens before it is a warning.
  void set_unexpected_current_timeout(uint32_t ms) { this->unexpected_current_timeout_ms_ = ms; }
  void set_max_retries(uint8_t retries) { this->max_retries_ = retries; }
  void set_not_running_action(NotRunningAction action) { this->not_running_action_ = action; }
  void set_has_flow_sensor(bool has) { this->has_flow_ = has; }
  void set_has_current_sensor(bool has) { this->has_current_ = has; }
  void set_schedule_offset(uint8_t minutes) { this->schedule_offset_ = minutes; }
  void set_schedule_count(uint8_t count) { this->schedule_count_ = count; }
  void add_window(uint8_t schedule, uint16_t start, uint16_t end, uint8_t minutes_per_hour, uint8_t days);

  // Inputs, sampled by the caller before each tick
  void set_flow(Signal flow) { this->flow_ = flow; }
  void set_current(Signal current) { this->current_ = current; }

  // Commands
  void set_mode(PumpMode mode);
  void set_active_schedule(uint8_t index);
  /// The pump switch. A temporary override that ends at the next schedule transition.
  void manual(bool on);
  /// Run for a fixed time, in Auto mode, regardless of the schedule. The time counts from
  /// when the relay turns on, so a wait for the upstream pump or the minimum off-time does
  /// not shorten the run. A run that has not started within its own duration is dropped.
  void run_for(uint32_t ms, uint64_t now);
  /// Clear a fault, latched or waiting to retry. Does nothing, and returns false, while the
  /// cause can still be seen with the pump off: switching it on would only fault it again.
  bool reset_fault();
  /// Put back a fault that was saved before a restart: a latched one, or one that was waiting
  /// to retry together with the retries already used. The wait for a retry starts again.
  /// Does nothing, and returns false, for anything a pump cannot have saved: a reason it is
  /// never stopped for, or no fault at all. More retries than are allowed count as all used.
  bool restore_fault(Problem reason, FaultState state = FaultState::LATCHED, uint8_t retries = 0, uint64_t now = 0);

  // State
  PumpMode mode() const { return this->mode_; }
  uint8_t active_schedule() const { return this->active_schedule_; }
  uint8_t schedule_count() const { return this->schedule_count_; }
  RunningProof running_proof() const;
  /// True while the pump is proven to be running; see RunningProof.
  bool running() const { return this->running_; }
  /// How long the pump has been running without interruption, 0 when it is not.
  uint64_t running_for(uint64_t now) const { return this->running_ ? now - this->running_since_ms_ : 0; }
  FaultState fault_state() const { return this->fault_state_; }
  /// The retries used up since the pump last ran for long enough to forget them.
  uint8_t retries() const { return this->retries_; }
  /// The reason for the current fault, or else for the current warning.
  Problem problem() const;
  bool has_problem() const { return this->problem() != Problem::NONE; }
  uint32_t runtime_today_s() const { return static_cast<uint32_t>(this->runtime_today_ms_ / 1000); }
  /// True if the selected schedule calls for the pump at the given time.
  bool schedule_demand(const ClockTime &clock) const;

 protected:
  friend class PoolCore;
  friend class HeaterCore;

  void gather_(uint64_t now, const ClockTime &clock, bool service, bool booting);
  void decide_(uint64_t now);
  void prove_(uint64_t now);
  void not_running_(uint64_t now);
  void fault_(Problem reason, uint64_t now);
  void account_(uint64_t elapsed, const ClockTime &clock);
  void stop_(uint64_t now);
  bool dry_() const;
  /// True while the cause of the present fault can be seen without switching the pump on.
  bool fault_present_() const;
  Status running_status_() const;

  std::array<ScheduleWindow, POOL_CONTROL_MAX_WINDOWS> windows_{};
  uint64_t running_since_ms_{0};
  uint64_t proof_absent_since_ms_{0};
  uint64_t dry_since_ms_{0};
  uint64_t idle_since_ms_{0};
  uint64_t fault_since_ms_{0};
  uint64_t timed_until_ms_{0};
  uint64_t run_on_until_ms_{0};
  uint64_t runtime_today_ms_{0};
  uint32_t lead_time_ms_{5000};
  uint32_t run_on_time_ms_{5000};
  uint32_t timed_ms_{0};
  uint32_t prime_timeout_ms_{30000};
  uint32_t loss_timeout_ms_{5000};
  uint32_t retry_delay_ms_{300000};
  uint32_t unexpected_flow_timeout_ms_{30000};
  uint32_t unexpected_current_timeout_ms_{30000};
  uint16_t runtime_day_{0};
  uint8_t window_count_{0};
  uint8_t schedule_count_{0};
  uint8_t active_schedule_{0};
  uint8_t schedule_offset_{0};
  uint8_t max_retries_{2};
  uint8_t retries_{0};
  PumpMode mode_{PumpMode::AUTO};
  Override override_{Override::NONE};
  NotRunningAction not_running_action_{NotRunningAction::WARN};
  FaultState fault_state_{FaultState::NONE};
  Problem fault_reason_{Problem::NONE};
  Problem warning_{Problem::NONE};
  Signal flow_{Signal::UNKNOWN};
  Signal current_{Signal::UNKNOWN};
  Status hard_status_{Status::STARTING_UP};
  bool has_flow_{false};
  bool has_current_{false};
  bool override_anchor_{false};
  bool timed_{false};
  bool timed_counting_{false};
  bool run_on_{false};
  bool running_{false};
  bool proof_absent_{false};
  bool tripped_{false};
  bool dry_tracking_{false};
  bool idle_tracking_{false};
  bool runtime_day_set_{false};
  bool clock_valid_{false};
  // Recomputed on every tick
  bool schedule_wants_{false};
  bool own_demand_{false};
  bool child_wants_{false};
  bool wants_{false};
  bool soft_{false};
  bool hard_{false};
  bool hold_pump_{false};
  bool hold_heater_{false};
  bool active_{false};
};

class HeaterCore : public DeviceCore {
 public:
  HeaterCore() {
    this->min_on_ms_ = 180000;
    this->min_off_ms_ = 180000;
  }

  // Configuration
  void set_settle_time(uint32_t ms) { this->settle_time_ms_ = ms; }
  void set_cooldown_time(uint32_t ms) { this->cooldown_time_ms_ = ms; }
  void set_heat_deadband(float delta) { this->deadband_ = delta; }
  void set_heat_overrun(float delta) { this->overrun_ = delta; }
  void set_start_pump(bool start_pump) { this->start_pump_ = start_pump; }
  /// The checks below need a sensor in the water leaving the heater.
  void set_has_return_sensor(bool has) { this->has_return_ = has; }
  /// Above this return temperature the heater stops with a fault. NaN for no limit.
  void set_max_return_temperature(float temperature) { this->max_return_ = temperature; }
  /// How long the heater may fire before the return water must be warmer than the inlet.
  void set_ignition_timeout(uint32_t ms) { this->ignition_timeout_ms_ = ms; }
  void set_min_temperature_rise(float delta) { this->min_rise_ = delta; }
  /// Stop with a fault when the heater fires without heating, and not only warn about it.
  void set_not_heating_fault(bool fault) { this->not_heating_fault_ = fault; }
  /// Stop with a fault when the heater fires without a return temperature, and not only warn.
  void set_return_sensor_lost_fault(bool fault) { this->return_sensor_lost_fault_ = fault; }
  /// The longest the heater may fire without a break before it stops with a fault; 0 for no limit.
  void set_max_heating_time(uint32_t ms) { this->max_heating_ms_ = ms; }

  // Inputs, sampled by the caller before each tick. NaN when there is no usable reading.
  void set_temperature(float temperature) { this->temperature_in_ = temperature; }
  void set_return_temperature(float temperature) { this->return_in_ = temperature; }

  // Commands
  /// Heat mode on or off. Switching it off also resets a fault, as a pump's Off mode does.
  void set_heat(bool heat);
  void set_target_temperature(float target) { this->target_ = target; }
  /// Clear a fault. The heater may fire again once its minimum off-time has passed. Does
  /// nothing, and returns false, while the cause can still be seen with the heater off:
  /// firing it would only fault it again.
  bool reset_fault();
  /// Put back a fault that was saved before a restart. Does nothing, and returns false, for
  /// a reason a heater never latches.
  bool restore_fault(Problem reason);

  // State
  bool heat() const { return this->heat_; }
  float target_temperature() const { return this->target_; }
  /// The last temperature that was taken while it could be trusted; NaN until there is one.
  float current_temperature() const { return this->current_; }
  bool cooling_down() const { return this->cooldown_; }
  /// A heater fault is always latched: it stays until it is reset.
  bool has_fault() const { return this->fault_reason_ != Problem::NONE; }
  /// The reason for the fault, or else for the current warning.
  Problem problem() const;
  bool has_problem() const { return this->problem() != Problem::NONE; }

 protected:
  friend class PoolCore;

  bool pump_settled_(uint64_t now) const;
  void gather_(uint64_t now, bool service, bool booting);
  void decide_(uint64_t now);
  /// The checks on a heater that is firing. Returns the fault that must stop it, if any.
  Problem firing_fault_(uint64_t now) const;
  Problem firing_warning_(uint64_t now) const;
  /// True if the heater has fired for the ignition timeout and the water comes back no warmer.
  bool not_heating_(uint64_t now) const;
  /// True if a missing return temperature is a reason not to fire.
  bool return_blind_() const;
  /// True while the cause of the present fault can be seen without firing the heater.
  bool fault_present_() const;

  uint64_t cooldown_until_ms_{0};
  uint32_t settle_time_ms_{60000};
  uint32_t cooldown_time_ms_{600000};
  uint32_t ignition_timeout_ms_{300000};
  uint32_t max_heating_ms_{0};
  float deadband_{0.2778f};
  float overrun_{0.2778f};
  float target_{26.6667f};
  float max_return_{NAN};
  float min_rise_{1.1111f};
  float temperature_in_{NAN};
  float return_in_{NAN};
  float current_{NAN};
  Problem problem_{Problem::NONE};
  Problem firing_warning_now_{Problem::NONE};
  Problem fault_reason_{Problem::NONE};
  Status hard_status_{Status::STARTING_UP};
  bool has_return_{false};
  bool not_heating_fault_{false};
  bool return_sensor_lost_fault_{false};
  bool start_pump_{false};
  bool heat_{false};
  bool calling_{false};
  bool cooldown_{false};
  bool hard_{false};
};

/// Owns the tick: gathers every device's demand, then decides every relay in dependency order.
class PoolCore {
 public:
  void set_boot_delay(uint32_t ms) { this->boot_delay_ms_ = ms; }
  /// Pumps must be added upstream first: a pump after the pump it requires.
  void add_pump(PumpCore *pump);
  void add_heater(HeaterCore *heater);

  void set_service_mode(bool service) { this->service_ = service; }
  bool service_mode() const { return this->service_; }
  bool booting() const { return this->booting_; }

  /// Advance the controller. Call about once a second with a monotonic millisecond count.
  void tick(uint64_t now, const ClockTime &clock);
  /// Open every relay now and set every pump and heater to off. Skips run-on and cooldown.
  void stop_all(uint64_t now);

  size_t pump_count() const { return this->pump_count_; }
  size_t heater_count() const { return this->heater_count_; }
  PumpCore *pump(size_t index) const { return this->pumps_[index]; }
  HeaterCore *heater(size_t index) const { return this->heaters_[index]; }

 protected:
  std::array<PumpCore *, POOL_CONTROL_PUMP_COUNT> pumps_{};
  std::array<HeaterCore *, POOL_CONTROL_HEATER_COUNT> heaters_{};
  uint64_t boot_ms_{0};
  uint64_t last_tick_ms_{0};
  uint32_t boot_delay_ms_{30000};
  uint8_t pump_count_{0};
  uint8_t heater_count_{0};
  bool started_{false};
  bool booting_{true};
  bool service_{false};
};

}  // namespace esphome::pool_control
