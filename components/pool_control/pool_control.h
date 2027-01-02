#pragma once

#include <initializer_list>

#include "pool_core.h"

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/output/binary_output.h"
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

namespace esphome::pool_control {

class PoolControl;

/// What the ESPHome side of a pump and of a heater have in common: the relay output, the
/// interlock inputs and the status entities. The logic lives in PumpCore and HeaterCore.
class Equipment : public Parented<PoolControl> {
 public:
  void set_name(const char *name) { this->name_ = name; }
  void set_output(output::BinaryOutput *output) { this->output_ = output; }
  const char *get_name() const { return this->name_; }
#ifdef USE_BINARY_SENSOR
  void set_interlocks(std::initializer_list<binary_sensor::BinarySensor *> interlocks) {
    this->interlocks_ = interlocks;
  }
  void set_problem_binary_sensor(binary_sensor::BinarySensor *sensor) { this->problem_binary_sensor_ = sensor; }
  /// An input that shows what the relay or its contactor is actually doing.
  void set_feedback_sensor(binary_sensor::BinarySensor *sensor) { this->feedback_sensor_ = sensor; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_status_text_sensor(text_sensor::TextSensor *sensor) { this->status_text_sensor_ = sensor; }
#endif

  /// Called with the new status text whenever the status changes.
  template<typename F> void add_on_state_callback(F &&callback) {
    this->state_callback_.add(std::forward<F>(callback));
  }

 protected:
  friend class PoolControl;

  /// The feedback input as the core wants it; UNKNOWN without one or before its first state.
  Signal feedback_signal_() const;

  /// True if any interlock is active. An interlock that has no state yet counts as active.
  bool interlocked_() const;
  /// Drive the relay. Skipped when the state has not changed, unless forced.
  void write_output_(bool on, bool force);
  /// Log and publish the status and problem state when they change, and fire on_warning.
  void publish_status_(Status status, Problem warning, bool problem, bool force);

  LazyCallbackManager<void(const char *)> state_callback_;
  const char *name_{""};
  output::BinaryOutput *output_{nullptr};
#ifdef USE_BINARY_SENSOR
  FixedVector<binary_sensor::BinarySensor *> interlocks_;
  binary_sensor::BinarySensor *problem_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *feedback_sensor_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *status_text_sensor_{nullptr};
#endif
  Status published_status_{Status::STARTING_UP};
  Problem published_warning_{Problem::NONE};
  bool published_problem_{false};
  bool output_state_{false};
  bool output_written_{false};
};

class Pump final : public PumpCore, public Equipment {
 public:
  void set_preference_key(uint32_t key) { this->preference_key_ = key; }
  void set_sensor_timeout(uint32_t ms) { this->sensor_timeout_ms_ = ms; }
#ifdef USE_BINARY_SENSOR
  void set_flow_sensor(binary_sensor::BinarySensor *sensor) {
    this->flow_sensor_ = sensor;
    this->set_has_flow_sensor(true);
  }
  void set_running_binary_sensor(binary_sensor::BinarySensor *sensor) { this->running_binary_sensor_ = sensor; }
#endif
#ifdef USE_SENSOR
  void set_current_sensor(sensor::Sensor *sensor) {
    this->current_sensor_ = sensor;
    this->set_has_current_sensor(true);
  }
  void set_current_on_threshold(float amps) { this->current_on_threshold_ = amps; }
  void set_runtime_today_sensor(sensor::Sensor *sensor) { this->runtime_today_sensor_ = sensor; }
#endif
#ifdef USE_SWITCH
  void set_pump_switch(switch_::Switch *sw) { this->pump_switch_ = sw; }
#endif
#ifdef USE_SELECT
  void set_mode_select(select::Select *select) { this->mode_select_ = select; }
  void set_schedule_select(select::Select *select) { this->schedule_select_ = select; }
#endif

  // Commands from entities and actions. Unlike the PumpCore calls they wrap, these also
  // save what must survive a restart and update the entities that show it.
  void command_mode(PumpMode mode);
  void command_mode_index(size_t index) { this->command_mode(static_cast<PumpMode>(index)); }
  void command_schedule(size_t index);
  void command_manual(bool on) { this->manual(on); }
  void command_run_for(uint32_t ms);
  void command_reset_fault();

  bool has_fault() const { return this->fault_state() != FaultState::NONE; }

 protected:
  friend class PoolControl;

  void setup_();
  void dump_config_();
  /// Read the sensors into the core, ahead of a tick.
  void sample_(uint64_t now);
  /// Publish what a tick changed, save what must persist, and fire on_fault.
  void publish_(bool force);
  void publish_selects_();
  void save_();

  /// What survives a restart: only things the user set, plus a fault and its retries.
  struct Saved {
    uint8_t mode;
    uint8_t schedule;
    uint8_t fault;
    uint8_t fault_state;
    uint8_t retries;
    bool operator==(const Saved &other) const = default;
  } __attribute__((packed));
  /// What save_() would write now.
  Saved snapshot_() const;

  ESPPreferenceObject pref_;
  Saved saved_{};
  uint32_t preference_key_{0};
  uint32_t sensor_timeout_ms_{30000};
  uint32_t published_runtime_s_{UINT32_MAX};
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *flow_sensor_{nullptr};
  binary_sensor::BinarySensor *running_binary_sensor_{nullptr};
#endif
#ifdef USE_SENSOR
  sensor::Sensor *current_sensor_{nullptr};
  sensor::Sensor *runtime_today_sensor_{nullptr};
  uint64_t current_seen_ms_{0};
  float current_on_threshold_{0.5f};
  bool current_seen_{false};
#endif
#ifdef USE_SWITCH
  switch_::Switch *pump_switch_{nullptr};
#endif
#ifdef USE_SELECT
  select::Select *mode_select_{nullptr};
  select::Select *schedule_select_{nullptr};
#endif
  FaultState published_fault_state_{FaultState::NONE};
  bool published_relay_{false};
  bool published_running_{false};
};

#ifdef USE_POOL_CONTROL_HEATER
class Heater final : public HeaterCore, public Equipment {
 public:
  void set_temperature_sensor(sensor::Sensor *sensor) { this->temperature_sensor_ = sensor; }
  void set_temperature_timeout(uint32_t ms) { this->temperature_timeout_ms_ = ms; }
  void set_return_temperature_sensor(sensor::Sensor *sensor) {
    this->return_temperature_sensor_ = sensor;
    this->set_has_return_sensor(true);
  }
  void set_preference_key(uint32_t key) { this->preference_key_ = key; }

  /// Clear a fault, save that it is gone and say so in the log.
  void command_reset_fault();

  /// Called after every tick, for the climate entity to pick up what changed.
  template<typename F> void add_on_update_callback(F &&callback) {
    this->update_callback_.add(std::forward<F>(callback));
  }

 protected:
  friend class PoolControl;

  void setup_();
  void dump_config_();
  void sample_(uint64_t now);
  void publish_(bool force);
  /// Save the fault, or that there is none, when that has changed.
  void save_();

  LazyCallbackManager<void()> update_callback_;
  ESPPreferenceObject pref_;
  sensor::Sensor *temperature_sensor_{nullptr};
  sensor::Sensor *return_temperature_sensor_{nullptr};
  uint64_t temperature_seen_ms_{0};
  uint64_t return_temperature_seen_ms_{0};
  float temperature_{NAN};
  float return_temperature_{NAN};
  uint32_t temperature_timeout_ms_{120000};
  uint32_t preference_key_{0};
  Problem saved_fault_{Problem::NONE};
  bool temperature_seen_{false};
  bool return_temperature_seen_{false};
  bool published_fault_{false};
};
#endif  // USE_POOL_CONTROL_HEATER

class PoolControl final : public Component, public PoolCore {
 public:
  void setup() override;
  void dump_config() override;
  void on_shutdown() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void register_pump(Pump *pump) { this->add_pump(pump); }
#ifdef USE_POOL_CONTROL_HEATER
  void register_heater(Heater *heater) { this->add_heater(heater); }
#endif
#ifdef USE_TIME
  void set_time(time::RealTimeClock *time) { this->time_ = time; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_interlocks(std::initializer_list<binary_sensor::BinarySensor *> interlocks) {
    this->interlocks_ = interlocks;
  }
#endif
#ifdef USE_SWITCH
  void set_service_mode_switch(switch_::Switch *sw) { this->service_mode_switch_ = sw; }
#endif

  /// Service mode stops everything and blocks every start. It survives a restart.
  void command_service_mode(bool service);
  /// Open every relay now and set every pump and heater to off.
  void command_stop_all();

  /// Called with the device name and the reason when a pump or heater is stopped by a fault.
  template<typename F> void add_on_fault_callback(F &&callback) {
    this->fault_callback_.add(std::forward<F>(callback));
  }
  /// Called with the device name and the reason when a warning is raised.
  template<typename F> void add_on_warning_callback(F &&callback) {
    this->warning_callback_.add(std::forward<F>(callback));
  }

 protected:
  friend class Equipment;
  friend class Pump;
#ifdef USE_POOL_CONTROL_HEATER
  friend class Heater;
#endif

  Pump *pump_at_(size_t index) const { return static_cast<Pump *>(this->pump(index)); }
#ifdef USE_POOL_CONTROL_HEATER
  Heater *heater_at_(size_t index) const { return static_cast<Heater *>(this->heater(index)); }
#endif
  void tick_();
  /// Drive every relay to the state the core decided: openings first, heaters before pumps.
  void write_outputs_(bool force);
  void publish_(bool force);

  LazyCallbackManager<void(const char *, const char *)> fault_callback_;
  LazyCallbackManager<void(const char *, const char *)> warning_callback_;
  ESPPreferenceObject service_pref_;
#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  FixedVector<binary_sensor::BinarySensor *> interlocks_;
#endif
#ifdef USE_SWITCH
  switch_::Switch *service_mode_switch_{nullptr};
#endif
  uint8_t ticks_since_reassert_{0};
  bool published_{false};
};

}  // namespace esphome::pool_control
