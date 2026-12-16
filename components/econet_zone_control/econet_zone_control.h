#pragma once

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/econet/econet.h"
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif

namespace esphome::econet_zone_control {

struct ModeEntry {
  uint8_t id;
  climate::ClimateMode mode;
};

struct FanModeEntry {
  float minimum_temperature_delta;
  uint8_t id;
};

class EcoNetZoneControl;

struct EconetZone {
  int8_t request_mod;
  uint32_t src_adr;
  bool is_primary;
  float cached_temperature{NAN};
  float cached_humidity{NAN};
  float cached_target_low_f{NAN};
  float cached_target_high_f{NAN};
  climate::ClimateMode cached_mode{climate::CLIMATE_MODE_OFF};
  int16_t cached_fan_mode{-1};  // -1 = not yet received
  int16_t cached_fan_mode_no_schedule{-1};
  EcoNetZoneControl *parent{nullptr};  ///< Set in setup(); lets listeners capture one pointer.
};

class EcoNetZoneControl final : public climate::Climate, public Component, public econet::EconetClient {
#ifdef USE_SWITCH
  SUB_SWITCH(idle_fan_control)
#endif

 public:
  void init_zones(size_t size) { this->zones_.init(size); }
  void add_zone(int8_t request_mod, uint32_t src_adr, bool is_primary) {
    this->zones_.push_back({request_mod, src_adr, is_primary});
  }
  void set_operating_mode_id(const char *id) { this->operating_mode_id_ = id; }
  void set_mode_id(const char *id) { this->mode_id_ = id; }
  void init_modes(size_t size) { this->modes_.init(size); }
  void add_mode(uint8_t id, climate::ClimateMode mode) { this->modes_.push_back({id, mode}); }
  void set_automatic_fan_mode(uint8_t mode) { this->automatic_fan_mode_ = mode; }
  void init_fan_modes(size_t size) { this->fan_modes_.init(size); }
  void add_fan_mode(float min_delta, uint8_t id) { this->fan_modes_.push_back({min_delta, id}); }
  void set_current_temperature_id(const char *id) { this->current_temperature_id_ = id; }
  void set_target_temperature_low_id(const char *id) { this->target_temperature_low_id_ = id; }
  void set_target_temperature_high_id(const char *id) { this->target_temperature_high_id_ = id; }
  void set_fan_mode_id(const char *id) { this->fan_mode_id_ = id; }
  void set_fan_mode_no_schedule_id(const char *id) { this->fan_mode_no_schedule_id_ = id; }
  void set_current_humidity_id(const char *id) { this->current_humidity_id_ = id; }

  /// Enable or disable running the fans at the configured speeds while idle. When disabled every
  /// zone is left on the automatic fan mode.
  void set_idle_fan_control(bool enabled);

  void setup() override;
  void dump_config() override;

 protected:
  climate::ClimateTraits traits() override;
  void control(const climate::ClimateCall &call) override;

  // Called by listeners to re-evaluate all sync and fan logic
  void update_zones_();
  // Called by the operating mode listener
  void update_current_action_();
  // Called by update_zones_
  void update_zone_fan_mode_();
  // Forget the locked zones and fan speed so the next update evaluates and writes immediately
  void reset_fan_locks_();

  // Pointer to primary zone — set in setup() after zones_ is fully populated
  EconetZone *primary_zone_{nullptr};
  FixedVector<EconetZone> zones_;
  /// What the operating mode datapoint last reported, classified as it arrived.
  climate::ClimateAction operating_mode_action_{climate::CLIMATE_ACTION_IDLE};
  uint8_t automatic_fan_mode_{0};
  bool idle_fan_control_{true};  ///< False = leave all zones on automatic while idle.
  FixedVector<FanModeEntry> fan_modes_;
  FixedVector<ModeEntry> modes_;
  const char *current_temperature_id_{nullptr};
  const char *target_temperature_low_id_{nullptr};
  const char *target_temperature_high_id_{nullptr};
  const char *fan_mode_id_{nullptr};
  const char *fan_mode_no_schedule_id_{nullptr};
  const char *current_humidity_id_{nullptr};
  const char *operating_mode_id_{nullptr};
  const char *mode_id_{nullptr};
  const EconetZone *locked_min_zone_{nullptr};
  const EconetZone *locked_max_zone_{nullptr};
  uint64_t zone_lock_until_{0};
  uint8_t last_fan_mode_{0xFF};      ///< Last spread_mode written; 0xFF = never written.
  uint64_t fan_mode_lock_until_{0};  ///< Do not change spread_mode before this millis_64() timestamp.
};

}  // namespace esphome::econet_zone_control
