#pragma once

// The hardware-independent decisions of pool_controller: which schedule runtime covers a slot,
// whether a slot's runtime target is met, how a persisted run state is resumed after a restart,
// how anomaly detection reads the current, and the heater's bang-bang thresholds. Nothing here
// includes an ESPHome header, so all of it is unit tested on a desktop
// (see tests/components/pool_controller). The ESPHome classes keep the state, the logging and
// the side effects, and call into these functions for the decisions.

#include <cstddef>
#include <cstdint>

namespace esphome::pool_controller {

// Minimum time the pump must stay off between duty cycles, protecting the motor from short-cycling.
static constexpr uint32_t MIN_OFF_TIME_MS = 5u * 60u * 1000u;
// Length of a runtime slot; runtime targets are expressed per 1-hour slot.
static constexpr uint32_t SLOT_SECONDS = 60u * 60u;

/// A single time window within a schedule.
struct ScheduleRuntime {
  uint16_t start_minute;     ///< Minutes since midnight (0-1380)
  uint16_t end_minute;       ///< Minutes since midnight (60-1440, 1440 = 24:00)
  uint8_t minutes_per_hour;  ///< Minutes to run per hour within this window
  uint8_t days_of_week;      ///< Bitmask: bit0=Sun, bit1=Mon, ..., bit6=Sat; 0x7F = every day
};

/// Snapshot of a pump's operating state, persisted periodically and on every state change so
/// that a restart can resume mid-slot instead of starting over. Everything here is wall-clock
/// based: millis_64() restarts at zero on boot and says nothing about how long the device was
/// down, which is exactly what the restore decision needs to know.
struct PumpRunState {
  uint32_t saved_utc{0};        ///< Unix time this snapshot was taken. 0 = never saved.
  uint32_t slot_hour{0};        ///< Hours since the Unix epoch, naming the 1-hour slot runtime_seconds belongs to.
  uint32_t runtime_seconds{0};  ///< Runtime accumulated within that slot, including the then-in-flight portion.
  uint32_t off_since_utc{0};    ///< Unix time the pump last stopped; 0 if it was still running when saved.
};

/// Persisted baseline data for current-draw anomaly detection.
struct AnomalyBaseline {
  float steady_state{0.0f};  ///< EMA baseline of steady-state run current (amps).
  float drift_ema{0.0f};     ///< Slow EMA for long-term bearing-wear/prime-loss detection.
  float startup_peak{0.0f};  ///< Average inrush peak measured during the startup window.
  uint32_t sample_count{0};  ///< Steady-state samples used to build steady_state; also Welford n for var_*.
  uint8_t startup_runs{0};   ///< Pump-start cycles contributing to startup_peak.
  // Welford accumulators for steady-state variance, built up during the learning phase only
  // (frozen once baseline_locked_). Expected stdev = sqrt(var_m2 / (sample_count - 1)).
  float var_mean{0.0f};
  float var_m2{0.0f};
};

// ── Schedules ──────────────────────────────────────────────────────────────────

/// Returns the runtime among `runtimes[0..count)` that covers the slot starting at
/// `slot_start_minute` on `day_of_week` (1=Sun..7=Sat), or nullptr if none does. The first
/// match wins.
const ScheduleRuntime *find_runtime(const ScheduleRuntime *runtimes, size_t count, uint16_t slot_start_minute,
                                    uint8_t day_of_week);

/// The runtime a slot asks for, in seconds; 0 when no runtime covers it.
uint32_t runtime_target_seconds(const ScheduleRuntime *runtime);

/// True once a pump has run enough for the slot and should stop. A full-window target
/// (3600 s) is never met: the pump runs the whole slot and the hourly reset clears the counter
/// without stopping it. A zero target is always met.
bool slot_target_met(uint32_t target_seconds, uint32_t runtime_seconds);

// ── Restart resume ─────────────────────────────────────────────────────────────

/// The snapshot to persist for a pump. `last_off_utc` is the pump's recorded stop time, which
/// is stamped with `now_utc` when the pump is off and has none; the caller keeps the result.
PumpRunState make_run_state(uint32_t now_utc, uint32_t runtime_seconds, bool running, uint32_t &last_off_utc);

enum class RestoreOutcome : uint8_t {
  NO_STATE,  ///< Nothing was ever saved.
  FUTURE,    ///< The snapshot is timestamped after now; the clock moved backwards.
  TOO_OLD,   ///< The outage was longer than max_resume_age.
  RESUMED,   ///< The fields below apply.
};

struct RestorePlan {
  RestoreOutcome outcome{RestoreOutcome::NO_STATE};
  uint32_t age_s{0};             ///< How old the snapshot is (FUTURE: 0).
  bool same_slot{false};         ///< The snapshot belongs to the slot now running.
  uint32_t runtime_seconds{0};   ///< Runtime to resume with.
  uint32_t last_off_utc{0};      ///< When the pump stopped; 0 = it was running, leave the field alone.
  uint32_t remaining_off_ms{0};  ///< Minimum off-time still to serve, from now.
};

/// Decides how a saved snapshot is resumed at `now_utc`.
RestorePlan plan_restore(const PumpRunState &state, uint32_t now_utc, uint32_t max_age_s);

// ── Anomaly detection ──────────────────────────────────────────────────────────

/// Folds one steady-state sample into a baseline that is still learning. `samples_before` is
/// the number of samples already in it; the caller increments the count.
void learn_sample(AnomalyBaseline &baseline, uint32_t samples_before, float current);

struct MonitorVerdict {
  const char *reason{nullptr};  ///< Non-null: assert the anomaly and fire with this reason.
  bool clear{false};            ///< The current is back in spec: clear the anomaly.
};

/// Checks one steady-state sample against a locked baseline. Updates the drift EMA, the live
/// spread EMA and the out-of-band streak; `detected` is whether an anomaly is already latched.
MonitorVerdict monitor_sample(AnomalyBaseline &baseline, float &spread_ema, uint8_t &oob_streak, bool detected,
                              float threshold_pct, float current);

/// Folds a run's inrush peak (> 0) into the startup reference. Returns true when the peak is
/// low enough against the reference to report NO_STARTUP_SPIKE (only when `detected` is false).
bool fold_startup_peak(AnomalyBaseline &baseline, float peak, bool detected);

// ── Heater ─────────────────────────────────────────────────────────────────────

/// Bang-bang control: whether the heater should be on, given whether it is on now. It turns
/// off at target + overrun and on at target - deadband.
bool heater_should_heat(bool active, float temperature, float target, float deadband, float overrun);

/// Converts a sensor reading to °C.
float to_celsius(float value, bool fahrenheit);

}  // namespace esphome::pool_controller
