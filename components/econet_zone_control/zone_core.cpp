#include "zone_core.h"

namespace esphome::econet_zone_control {

OperatingAction action_from_operating_mode(const std::string &state) {
  // "Off" is matched first and deliberately shares the fallback's body: it must win over a
  // state string that also contains another keyword, so it cannot be folded into the else.
  if (state.find("Off") != std::string::npos)  // NOLINT(bugprone-branch-clone)
    return OperatingAction::IDLE;
  if (state.find("Heat") != std::string::npos)
    return OperatingAction::HEATING;
  if (state.find("Cool") != std::string::npos)
    return OperatingAction::COOLING;
  if (state.find("Fan") != std::string::npos)
    return OperatingAction::FAN;
  return OperatingAction::IDLE;
}

LockReset lock_reset_for_transition(ActionClass from, ActionClass to) {
  // Leaving idle: the zones are re-evaluated fresh when idle comes back
  if (from == ActionClass::IDLE && to != ActionClass::IDLE)
    return LockReset::ALL;
  // Entering idle from an active state: the first speed is written straight away. The zone
  // selection is kept, as the hottest and coldest zones should not have changed meanwhile.
  if (to == ActionClass::IDLE && from == ActionClass::ACTIVE)
    return LockReset::DEBOUNCE;
  return LockReset::NONE;
}

uint8_t select_fan_mode(float delta, const FanModeEntry *begin, const FanModeEntry *end, uint8_t automatic_fan_mode) {
  const FanModeEntry *best = nullptr;
  for (const FanModeEntry *entry = begin; entry != end; ++entry) {
    if (entry->minimum_temperature_delta <= delta) {
      if (best == nullptr || entry->minimum_temperature_delta > best->minimum_temperature_delta)
        best = entry;
    }
  }
  return (best != nullptr) ? best->id : automatic_fan_mode;
}

bool FanLocks::lock_zones(size_t min_zone, size_t max_zone, uint64_t now) {
  bool changed = this->min_zone_ != min_zone || this->max_zone_ != max_zone;
  this->min_zone_ = min_zone;
  this->max_zone_ = max_zone;
  this->zone_lock_until_ = now + ZONE_LOCK_MS;
  return changed;
}

FanLocks::Debounce FanLocks::debounce(uint8_t fan_mode, uint64_t now) {
  if (!this->fan_mode_written_) {
    // First application since boot or a reset: write immediately
    this->fan_mode_written_ = true;
    this->last_fan_mode_ = fan_mode;
    this->fan_mode_lock_until_ = now + FAN_MODE_LOCK_MS;
    return Debounce::FIRST;
  }
  if (fan_mode == this->last_fan_mode_)
    return Debounce::UNCHANGED;
  if (now < this->fan_mode_lock_until_)
    return Debounce::DEFERRED;  // hold the current mode
  this->last_fan_mode_ = fan_mode;
  this->fan_mode_lock_until_ = now + FAN_MODE_LOCK_MS;
  return Debounce::CHANGED;
}

}  // namespace esphome::econet_zone_control
