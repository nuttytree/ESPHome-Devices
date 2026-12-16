#include "econet_zone_control.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <string>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::econet_zone_control {

ESPHOME_LOG_TAG(TAG, "econet_zone_control");

namespace {
inline float fahrenheit_to_celsius(float f) { return (f - 32.0f) * 5.0f / 9.0f; }
inline float celsius_to_fahrenheit(float c) { return c * 9.0f / 5.0f + 32.0f; }

// Maps the operating mode datapoint's text to the action it reports. Done once when the
// datapoint arrives, so the string itself never has to be kept.
climate::ClimateAction action_from_operating_mode(const std::string &state) {
  // "Off" is matched first and deliberately shares the fallback's body: it must win over a
  // state string that also contains another keyword, so it cannot be folded into the else.
  if (state.find("Off") != std::string::npos)  // NOLINT(bugprone-branch-clone)
    return climate::CLIMATE_ACTION_IDLE;
  if (state.find("Heat") != std::string::npos)
    return climate::CLIMATE_ACTION_HEATING;
  if (state.find("Cool") != std::string::npos)
    return climate::CLIMATE_ACTION_COOLING;
  if (state.find("Fan") != std::string::npos)
    return climate::CLIMATE_ACTION_FAN;
  return climate::CLIMATE_ACTION_IDLE;
}
}  // namespace

void EcoNetZoneControl::setup() {
#ifdef USE_SWITCH
  if (this->idle_fan_control_switch_ != nullptr)
    this->idle_fan_control_switch_->restore(this->idle_fan_control_);
#endif

  // Locate primary zone pointer now that zones_ is fully populated
  for (auto &zone : this->zones_) {
    if (zone.is_primary) {
      this->primary_zone_ = &zone;
      break;
    }
  }
  if (this->primary_zone_ == nullptr) {
    ESP_LOGE(TAG, "No primary zone configured — component will not function");
    return;
  }

  // Register per-zone listeners
  for (auto &zone_cfg : this->zones_) {
    EconetZone *zp = &zone_cfg;
    // The listeners capture only zp, so Callback::create stores them inline rather than on the heap.
    zp->parent = this;

    if (this->mode_id_ != nullptr && *this->mode_id_) {
      this->parent_->register_listener(
          this->mode_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            auto *it = std::find_if(zp->parent->modes_.begin(), zp->parent->modes_.end(),
                                    [&](const ModeEntry &m) { return m.id == dp.value_enum; });
            if (it == zp->parent->modes_.end()) {
              ESP_LOGW(TAG, "Zone src_adr=0x%08" PRIX32 " unknown mode enum %u", zp->src_adr, dp.value_enum);
              return;
            }
            zp->cached_mode = it->mode;
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }

    if (this->current_temperature_id_ != nullptr && *this->current_temperature_id_) {
      this->parent_->register_listener(
          this->current_temperature_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            zp->cached_temperature = fahrenheit_to_celsius(dp.value_float);
            ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " current_temperature=%.1f°C (%.1f°F)", zp->src_adr,
                     zp->cached_temperature, dp.value_float);
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }

    if (this->target_temperature_low_id_ != nullptr && *this->target_temperature_low_id_) {
      this->parent_->register_listener(
          this->target_temperature_low_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            zp->cached_target_low_f = dp.value_float;
            ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " target_temperature_low=%.1f°F", zp->src_adr, dp.value_float);
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }

    if (this->target_temperature_high_id_ != nullptr && *this->target_temperature_high_id_) {
      this->parent_->register_listener(
          this->target_temperature_high_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            zp->cached_target_high_f = dp.value_float;
            ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " target_temperature_high=%.1f°F", zp->src_adr, dp.value_float);
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }

    if (this->current_humidity_id_ != nullptr && *this->current_humidity_id_) {
      this->parent_->register_listener(
          this->current_humidity_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            zp->cached_humidity = dp.value_float;
            ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " current_humidity=%.1f%%", zp->src_adr, zp->cached_humidity);
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }

    if (this->fan_mode_id_ != nullptr && *this->fan_mode_id_) {
      this->parent_->register_listener(
          this->fan_mode_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " fan_mode reported as enum %u", zp->src_adr, dp.value_enum);
            zp->cached_fan_mode = dp.value_enum;
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }

    if (this->fan_mode_no_schedule_id_ != nullptr && *this->fan_mode_no_schedule_id_) {
      this->parent_->register_listener(
          this->fan_mode_no_schedule_id_, zone_cfg.request_mod, false,
          [zp](const econet::EconetDatapoint &dp) {
            ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " fan_mode_no_schedule reported as enum %u", zp->src_adr,
                     dp.value_enum);
            zp->cached_fan_mode_no_schedule = dp.value_enum;
            zp->parent->update_zones_();
          },
          false, zone_cfg.src_adr);
    }
  }

  // Top-level operating mode listener (not per-zone)
  if (this->operating_mode_id_ != nullptr && (*this->operating_mode_id_ != 0)) {
    this->parent_->register_listener(
        this->operating_mode_id_, this->request_mod_, this->request_once_,
        [this](const econet::EconetDatapoint &dp) {
          ESP_LOGV(TAG, "Operating mode datapoint: %s", dp.value_string.c_str());
          this->operating_mode_action_ = action_from_operating_mode(dp.value_string);
          this->update_current_action_();
        },
        false, this->src_adr_);
  }

  auto restore = this->restore_state_();
  if (restore.has_value()) {
    restore->to_call(this).perform();
  } else {
    this->mode = climate::CLIMATE_MODE_OFF;
  }

  this->update_current_action_();
}

void EcoNetZoneControl::dump_config() {
  auto dp = [](const char *id) -> const char * { return (id != nullptr && *id) ? id : LOG_STR_LITERAL("(none)"); };
  LOG_CLIMATE("", "EcoNet Zone Control", this);
  ESP_LOGCONFIG(TAG, "  Zones: %zu", this->zones_.size());
  for (const auto &zone : this->zones_) {
    ESP_LOGCONFIG(TAG, "    src_adr=0x%08" PRIX32 " request_mod=%d %s", zone.src_adr, zone.request_mod,
                  zone.is_primary ? LOG_STR_LITERAL("[PRIMARY]") : LOG_STR_LITERAL(""));
  }
  ESP_LOGCONFIG(TAG,
                "  Mode Datapoint: %s\n"
                "  Operating Mode Datapoint: %s\n"
                "  Automatic Fan Mode: %u\n"
                "  Current Temp Datapoint: %s\n"
                "  Target Temp Low Datapoint: %s",
                dp(this->mode_id_), dp(this->operating_mode_id_), this->automatic_fan_mode_,
                dp(this->current_temperature_id_), dp(this->target_temperature_low_id_));
  ESP_LOGCONFIG(TAG,
                "  Target Temp High Datapoint: %s\n"
                "  Fan Mode Datapoint: %s\n"
                "  Fan Mode No-Schedule Datapoint: %s\n"
                "  Humidity Datapoint: %s\n"
                "  Fan Modes:",
                dp(this->target_temperature_high_id_), dp(this->fan_mode_id_), dp(this->fan_mode_no_schedule_id_),
                dp(this->current_humidity_id_));
  for (const auto &entry : this->fan_modes_) {
    ESP_LOGCONFIG(TAG, "    min_delta >= %.1f°C -> enum %u", entry.minimum_temperature_delta, entry.id);
  }
#ifdef USE_SWITCH
  LOG_SWITCH("  ", "Idle Fan Control Switch", this->idle_fan_control_switch_);
#endif
}

climate::ClimateTraits EcoNetZoneControl::traits() {
  auto traits = climate::ClimateTraits();

  uint32_t flags = climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE | climate::CLIMATE_SUPPORTS_ACTION |
                   climate::CLIMATE_REQUIRES_TWO_POINT_TARGET_TEMPERATURE;
  if (this->current_humidity_id_ != nullptr && *this->current_humidity_id_)
    flags |= climate::CLIMATE_SUPPORTS_CURRENT_HUMIDITY;
  traits.set_feature_flags(flags);

  if (this->modes_.empty())
    traits.add_supported_mode(climate::CLIMATE_MODE_OFF);
  for (const auto &entry : this->modes_)
    traits.add_supported_mode(entry.mode);

  return traits;
}

void EcoNetZoneControl::control(const climate::ClimateCall &call) {
  // Write the requested changes directly to the primary zone's econet address.
  // Do NOT update cached values or publish state — wait for the listener to confirm.
  if (this->primary_zone_ == nullptr)
    return;

  if (call.get_mode().has_value() && this->mode_id_ != nullptr && *this->mode_id_) {
    auto *it = std::find_if(this->modes_.begin(), this->modes_.end(),
                            [&](const ModeEntry &m) { return m.mode == *call.get_mode(); });
    if (it != this->modes_.end()) {
      ESP_LOGD(TAG, "Control: set primary zone mode to enum %u", it->id);
      this->parent_->set_enum_datapoint_value(this->mode_id_, it->id, this->primary_zone_->src_adr);
    }
  }

  if (call.get_target_temperature_low().has_value() && this->target_temperature_low_id_ != nullptr &&
      *this->target_temperature_low_id_) {
    float val_f = celsius_to_fahrenheit(*call.get_target_temperature_low());
    ESP_LOGD(TAG, "Control: set primary zone target_low=%.1f°F", val_f);
    this->parent_->set_float_datapoint_value(this->target_temperature_low_id_, val_f, this->primary_zone_->src_adr);
  }

  if (call.get_target_temperature_high().has_value() && this->target_temperature_high_id_ != nullptr &&
      *this->target_temperature_high_id_) {
    float val_f = celsius_to_fahrenheit(*call.get_target_temperature_high());
    ESP_LOGD(TAG, "Control: set primary zone target_high=%.1f°F", val_f);
    this->parent_->set_float_datapoint_value(this->target_temperature_high_id_, val_f, this->primary_zone_->src_adr);
  }
}

void EcoNetZoneControl::update_zones_() {
  bool state_changed = false;

  // 1. Mirror primary zone values to this HA climate entity
  if (this->primary_zone_ != nullptr) {
    if (this->primary_zone_->cached_mode != this->mode) {
      this->mode = this->primary_zone_->cached_mode;
      state_changed = true;
    }

    if (!std::isnan(this->primary_zone_->cached_target_low_f)) {
      float new_low_c = fahrenheit_to_celsius(this->primary_zone_->cached_target_low_f);
      if (std::isnan(this->target_temperature_low) || std::abs(new_low_c - this->target_temperature_low) > 0.05f) {
        this->target_temperature_low = new_low_c;
        state_changed = true;
      }
    }

    if (!std::isnan(this->primary_zone_->cached_target_high_f)) {
      float new_high_c = fahrenheit_to_celsius(this->primary_zone_->cached_target_high_f);
      if (std::isnan(this->target_temperature_high) || std::abs(new_high_c - this->target_temperature_high) > 0.05f) {
        this->target_temperature_high = new_high_c;
        state_changed = true;
      }
    }
  }

  // 2. Current temperature — average across all zones
  {
    float sum = 0.0f;
    int count = 0;
    for (const auto &zone : this->zones_) {
      if (!std::isnan(zone.cached_temperature)) {
        sum += zone.cached_temperature;
        count++;
      }
    }
    float avg = (count > 0) ? (sum / count) : NAN;
    if (avg != this->current_temperature && !(std::isnan(avg) && std::isnan(this->current_temperature))) {
      this->current_temperature = avg;
      state_changed = true;
    }
  }

  // 3. Current humidity — average across all zones (if configured)
  if (this->current_humidity_id_ != nullptr && (*this->current_humidity_id_ != 0)) {
    float sum = 0.0f;
    int count = 0;
    for (const auto &zone : this->zones_) {
      if (!std::isnan(zone.cached_humidity)) {
        sum += zone.cached_humidity;
        count++;
      }
    }
    float avg = (count > 0) ? (sum / count) : NAN;
    if (avg != this->current_humidity && !(std::isnan(avg) && std::isnan(this->current_humidity))) {
      this->current_humidity = avg;
      state_changed = true;
    }
  }

  if (state_changed)
    this->publish_state();

  // 4. Keep non-primary zone target temps in sync with primary.
  //    Issue write commands only; do NOT update cached values — wait for listeners.
  if (this->primary_zone_ != nullptr) {
    for (auto &zone : this->zones_) {
      if (zone.is_primary)
        continue;

      if (this->target_temperature_low_id_ != nullptr && *this->target_temperature_low_id_ &&
          !std::isnan(this->primary_zone_->cached_target_low_f) &&
          (std::isnan(zone.cached_target_low_f) ||
           std::abs(zone.cached_target_low_f - this->primary_zone_->cached_target_low_f) >= 0.1f)) {
        ESP_LOGD(TAG, "Zone src_adr=0x%08" PRIX32 " target_low out of sync (%.1f vs %.1f°F), correcting", zone.src_adr,
                 zone.cached_target_low_f, this->primary_zone_->cached_target_low_f);
        this->parent_->set_float_datapoint_value(this->target_temperature_low_id_,
                                                 this->primary_zone_->cached_target_low_f, zone.src_adr);
      }

      if (this->target_temperature_high_id_ != nullptr && *this->target_temperature_high_id_ &&
          !std::isnan(this->primary_zone_->cached_target_high_f) &&
          (std::isnan(zone.cached_target_high_f) ||
           std::abs(zone.cached_target_high_f - this->primary_zone_->cached_target_high_f) >= 0.1f)) {
        ESP_LOGD(TAG, "Zone src_adr=0x%08" PRIX32 " target_high out of sync (%.1f vs %.1f°F), correcting", zone.src_adr,
                 zone.cached_target_high_f, this->primary_zone_->cached_target_high_f);
        this->parent_->set_float_datapoint_value(this->target_temperature_high_id_,
                                                 this->primary_zone_->cached_target_high_f, zone.src_adr);
      }
    }
  }

  // 5. Apply fan mode logic
  this->update_zone_fan_mode_();
}

void EcoNetZoneControl::update_current_action_() {
  climate::ClimateAction new_action;
  if (this->mode == climate::CLIMATE_MODE_OFF) {
    new_action = climate::CLIMATE_ACTION_OFF;
  } else if (this->operating_mode_id_ == nullptr || !*this->operating_mode_id_) {
    new_action = climate::CLIMATE_ACTION_IDLE;
  } else {
    new_action = this->operating_mode_action_;
  }
  if (new_action == this->action)
    return;

  // Reset zone lock when leaving idle/fan so zones are re-evaluated fresh on re-entry
  if ((this->action == climate::CLIMATE_ACTION_IDLE || this->action == climate::CLIMATE_ACTION_FAN) &&
      new_action != climate::CLIMATE_ACTION_IDLE && new_action != climate::CLIMATE_ACTION_FAN) {
    ESP_LOGD(TAG, "Exiting idle/fan state — resetting fan zone lock");
    this->reset_fan_locks_();
  }

  // Reset fan mode debounce when entering idle/fan from an active state so the
  // first temperature evaluation always writes immediately.  Zone selection lock
  // is intentionally preserved — the hottest/coldest zones shouldn't have
  // changed during the active cycle.
  if ((new_action == climate::CLIMATE_ACTION_IDLE || new_action == climate::CLIMATE_ACTION_FAN) &&
      this->action != climate::CLIMATE_ACTION_IDLE && this->action != climate::CLIMATE_ACTION_FAN &&
      this->action != climate::CLIMATE_ACTION_OFF) {
    ESP_LOGD(TAG, "Entering idle/fan from active state — resetting fan mode debounce");
    this->last_fan_mode_ = 0xFF;
    this->fan_mode_lock_until_ = 0;
  }

  this->action = new_action;
  this->update_zone_fan_mode_();
  this->publish_state();
}

void EcoNetZoneControl::set_idle_fan_control(bool enabled) {
  if (enabled == this->idle_fan_control_)
    return;
  ESP_LOGD(TAG, "Idle fan control %s", enabled ? LOG_STR_LITERAL("enabled") : LOG_STR_LITERAL("disabled"));
  this->idle_fan_control_ = enabled;
  // Don't make a manual change wait out a lock left over from before the switch was toggled
  this->reset_fan_locks_();
  this->update_zone_fan_mode_();
}

void EcoNetZoneControl::reset_fan_locks_() {
  this->locked_min_zone_ = nullptr;
  this->locked_max_zone_ = nullptr;
  this->zone_lock_until_ = 0;
  this->last_fan_mode_ = 0xFF;
  this->fan_mode_lock_until_ = 0;
}

void EcoNetZoneControl::update_zone_fan_mode_() {
  if (this->action == climate::CLIMATE_ACTION_OFF)
    return;

  // Wait until every zone has reported a temperature before touching fan modes
  for (const auto &zone : this->zones_) {
    if (std::isnan(zone.cached_temperature)) {
      ESP_LOGV(TAG, "Zone src_adr=0x%08" PRIX32 " has no temperature yet — deferring fan mode update", zone.src_adr);
      return;
    }
  }

  // For IDLE and FAN: calculate a target speed from the temp spread,
  // apply it only to the hottest and coldest zones, and leave the rest on automatic.
  // For any other active action, or with idle fan control disabled: all zones use automatic.
  uint8_t fan_mode = this->automatic_fan_mode_;
  const EconetZone *min_zone = nullptr;
  const EconetZone *max_zone = nullptr;

  if (this->idle_fan_control_ &&
      (this->action == climate::CLIMATE_ACTION_IDLE || this->action == climate::CLIMATE_ACTION_FAN)) {
    // Zone lock: once zones are assigned, keep them for 15 minutes to prevent flip-flopping.
    // Speed adjustments still happen freely; only the zone selection is frozen.
    uint64_t now = millis_64();
    if (this->locked_min_zone_ != nullptr && this->locked_max_zone_ != nullptr && now < this->zone_lock_until_) {
      // Lock still active — use locked zones directly, skip the scan entirely
      ESP_LOGV(TAG, "Fan zone lock active for %" PRIu64 " more seconds", (this->zone_lock_until_ - now) / 1000ull);
      min_zone = this->locked_min_zone_;
      max_zone = this->locked_max_zone_;
    } else {
      // Lock expired or not yet set — scan for hottest/coldest zones and lock them
      for (const auto &zone : this->zones_) {
        if (min_zone == nullptr || zone.cached_temperature < min_zone->cached_temperature)
          min_zone = &zone;
        if (max_zone == nullptr || zone.cached_temperature > max_zone->cached_temperature)
          max_zone = &zone;
      }
      // The schema requires at least two zones, so the scan always assigns both; bail out
      // rather than dereference null on the empty-zone path.
      if (min_zone == nullptr || max_zone == nullptr)
        return;
      if (this->locked_min_zone_ != min_zone || this->locked_max_zone_ != max_zone) {
        ESP_LOGD(TAG, "Fan zone lock set: min=0x%08" PRIX32 " max=0x%08" PRIX32 " for 15 minutes", min_zone->src_adr,
                 max_zone->src_adr);
      }
      this->locked_min_zone_ = min_zone;
      this->locked_max_zone_ = max_zone;
      this->zone_lock_until_ = now + (15ull * 60ull * 1000ull);
    }

    float delta = max_zone->cached_temperature - min_zone->cached_temperature;
    // Find the entry with the highest minimum_temperature_delta still <= current delta
    const FanModeEntry *best = nullptr;
    for (const auto &entry : this->fan_modes_) {
      if (entry.minimum_temperature_delta <= delta) {
        if (best == nullptr || entry.minimum_temperature_delta > best->minimum_temperature_delta)
          best = &entry;
      }
    }
    fan_mode = (best != nullptr) ? best->id : this->automatic_fan_mode_;

    // Fan mode change debounce (5 minutes).
    // Allow the first write through unconditionally; after that, hold the current
    // fan_mode for at least 5 minutes before switching to a new one.
    if (this->last_fan_mode_ == 0xFF) {
      // First application since boot or mode-change reset — write immediately.
      this->last_fan_mode_ = fan_mode;
      this->fan_mode_lock_until_ = now + (5ull * 60ull * 1000ull);
    } else if (fan_mode != this->last_fan_mode_) {
      if (now < this->fan_mode_lock_until_) {
        ESP_LOGD(TAG, "Fan mode change %u->%u deferred: lock active for %" PRIu64 " more seconds", this->last_fan_mode_,
                 fan_mode, (this->fan_mode_lock_until_ - now) / 1000ull);
        fan_mode = this->last_fan_mode_;  // hold the current mode
      } else {
        ESP_LOGD(TAG, "Fan mode changing: %u->%u (lock released)", this->last_fan_mode_, fan_mode);
        this->last_fan_mode_ = fan_mode;
        this->fan_mode_lock_until_ = now + (5ull * 60ull * 1000ull);
      }
    }
  }  // end IDLE/FAN block

  // Write to each zone: hottest and coldest get fan_mode, all others get automatic.
  auto write_fan = [&](const char *dp_id, auto EconetZone::*cache_field) {
    if (!dp_id || !*dp_id)
      return;
    for (auto &zone : this->zones_) {
      // min_zone and max_zone are either both set or both null (all zones on automatic)
      bool use_fan_mode = min_zone != nullptr && (&zone == min_zone || &zone == max_zone);
      uint8_t target = use_fan_mode ? fan_mode : this->automatic_fan_mode_;
      if (zone.*cache_field >= 0 && static_cast<uint8_t>(zone.*cache_field) == target)
        continue;
      ESP_LOGD(TAG, "Zone src_adr=0x%08" PRIX32 " set %s to enum %u", zone.src_adr, dp_id, target);
      this->parent_->set_enum_datapoint_value(dp_id, target, zone.src_adr);
    }
  };

  write_fan(this->fan_mode_id_, &EconetZone::cached_fan_mode);
  write_fan(this->fan_mode_no_schedule_id_, &EconetZone::cached_fan_mode_no_schedule);
}

}  // namespace esphome::econet_zone_control
