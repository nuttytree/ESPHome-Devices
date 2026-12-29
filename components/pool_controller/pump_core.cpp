#include "pump_core.h"

#include <cmath>

namespace esphome::pool_controller {

// ── Schedules ──────────────────────────────────────────────────────────────────

const ScheduleRuntime *find_runtime(const ScheduleRuntime *runtimes, size_t count, uint16_t slot_start_minute,
                                    uint8_t day_of_week) {
  // day_of_week: 1=Sun..7=Sat; bitmask: bit0=Sun..bit6=Sat
  uint8_t day_mask = static_cast<uint8_t>(1u << (day_of_week - 1));

  for (size_t i = 0; i < count; i++) {
    const ScheduleRuntime &rt = runtimes[i];
    if (slot_start_minute >= rt.start_minute && slot_start_minute < rt.end_minute) {
      if (rt.days_of_week & day_mask)
        return &rt;
    }
  }
  return nullptr;
}

uint32_t runtime_target_seconds(const ScheduleRuntime *runtime) {
  // Target on-time for this 1-hour window: minutes_per_hour converted to seconds.
  if (runtime != nullptr && runtime->minutes_per_hour > 0)
    return static_cast<uint32_t>(runtime->minutes_per_hour) * 60;
  return 0;
}

bool slot_target_met(uint32_t target_seconds, uint32_t runtime_seconds) {
  // A full-window target (60 min/hr = 3600 s) means run continuously for the entire
  // 1-hour slot.  Never turn the pump off because the runtime counter caught up to
  // the target — the hourly reset will clear the counter without stopping the pump.
  const bool full_window = (target_seconds == SLOT_SECONDS);
  return !full_window && (target_seconds == 0 || runtime_seconds >= target_seconds);
}

// ── Restart resume ─────────────────────────────────────────────────────────────

PumpRunState make_run_state(uint32_t now_utc, uint32_t runtime_seconds, bool running, uint32_t &last_off_utc) {
  PumpRunState state{};
  state.saved_utc = now_utc;
  state.slot_hour = state.saved_utc / SLOT_SECONDS;
  state.runtime_seconds = runtime_seconds;

  if (running) {
    state.off_since_utc = 0;  // Running: restore reads this as "the only stop was the restart".
  } else {
    // Off, but with no recorded stop time — the pump has not run yet, or it stopped before the
    // clock was valid. Stamp now rather than leaving 0, which restore would misread as "was
    // running" and let the pump start with no minimum off-time at all. Under-estimating how
    // long it has been off is the safe direction: it can only lengthen that wait, never skip it.
    if (last_off_utc == 0)
      last_off_utc = state.saved_utc;
    state.off_since_utc = last_off_utc;
  }
  return state;
}

RestorePlan plan_restore(const PumpRunState &state, uint32_t now_utc, uint32_t max_age_s) {
  RestorePlan plan;
  if (state.saved_utc == 0) {
    plan.outcome = RestoreOutcome::NO_STATE;
    return plan;
  }

  if (now_utc < state.saved_utc) {
    plan.outcome = RestoreOutcome::FUTURE;
    return plan;
  }

  plan.age_s = now_utc - state.saved_utc;
  if (plan.age_s > max_age_s) {
    plan.outcome = RestoreOutcome::TOO_OLD;
    return plan;
  }

  plan.outcome = RestoreOutcome::RESUMED;
  // Runtime only carries over within the same hour slot. A slot boundary crossed while the
  // device was down is an hourly reset nobody was running to perform: without this the stale
  // count would be compared against the new slot's target and suppress the run entirely.
  const uint32_t slot_hour = now_utc / SLOT_SECONDS;
  plan.same_slot = (slot_hour == state.slot_hour);
  plan.runtime_seconds = plan.same_slot ? state.runtime_seconds : 0;

  // Minimum off-time. If the pump was running when the snapshot was taken, the stop was the
  // restart itself rather than the end of a duty cycle — there is no short-cycling to protect
  // against, so let the schedule bring it straight back up. Otherwise credit the off-time
  // already served, which the wall clock covers across the outage.
  if (state.off_since_utc != 0) {
    plan.last_off_utc = state.off_since_utc;
    const uint32_t off_for_s = (now_utc > state.off_since_utc) ? now_utc - state.off_since_utc : 0;
    if (off_for_s < MIN_OFF_TIME_MS / 1000)
      plan.remaining_off_ms = MIN_OFF_TIME_MS - off_for_s * 1000;
  }
  return plan;
}

// ── Anomaly detection ──────────────────────────────────────────────────────────

// Minimum startup runs before inrush-peak comparison begins.
static constexpr uint8_t ANOMALY_MIN_STARTUP_RUNS = 3;
// Consecutive out-of-band samples required before an anomaly is asserted (debounce).
static constexpr uint8_t ANOMALY_DEBOUNCE_SAMPLES = 3;
// Fast EWMA alpha for the live spread estimate (responds within ~10 samples).
static constexpr float EMA_SPREAD_ALPHA = 0.1f;
// Live spread must exceed the learned baseline stdev by this factor to trip VARIANCE_SPIKE.
static constexpr float ANOMALY_VARIANCE_MULTIPLIER = 4.0f;
// Alpha for steady-state EMA during the learning phase.
static constexpr float EMA_LEARN_ALPHA = 0.1f;
// Alpha for the long-term drift EMA (very slow; 1 000-sample memory).
static constexpr float EMA_DRIFT_ALPHA = 0.001f;

void learn_sample(AnomalyBaseline &baseline, uint32_t samples_before, float current) {
  if (samples_before == 0) {
    baseline.steady_state = current;
    baseline.drift_ema = current;
    baseline.var_mean = current;
    baseline.var_m2 = 0.0f;
  } else {
    baseline.steady_state = EMA_LEARN_ALPHA * current + (1.0f - EMA_LEARN_ALPHA) * baseline.steady_state;
    baseline.drift_ema = EMA_LEARN_ALPHA * current + (1.0f - EMA_LEARN_ALPHA) * baseline.drift_ema;
    // Welford variance over the learning window; n = samples_before + 1 (this sample).
    const float delta = current - baseline.var_mean;
    baseline.var_mean += delta / static_cast<float>(samples_before + 1);
    baseline.var_m2 += delta * (current - baseline.var_mean);
  }
}

MonitorVerdict monitor_sample(AnomalyBaseline &baseline, float &spread_ema, uint8_t &oob_streak, bool detected,
                              float threshold_pct, float current) {
  MonitorVerdict verdict;

  // Update the slow drift EMA.
  baseline.drift_ema = EMA_DRIFT_ALPHA * current + (1.0f - EMA_DRIFT_ALPHA) * baseline.drift_ema;

  const float steady = baseline.steady_state;
  if (steady <= 0.0f)
    return verdict;

  // Trip band: |deviation| beyond this, sustained for ANOMALY_DEBOUNCE_SAMPLES consecutive
  // samples, asserts the anomaly. Clear band is half that (hysteresis) so the flag doesn't
  // re-arm right at the trip boundary — current must settle solidly back toward baseline.
  const float band = steady * (threshold_pct / 100.0f);
  const float clear_band = band * 0.5f;
  const float deviation = current - steady;
  const bool out_of_band = std::fabs(deviation) > band;

  // Long-term drift: slow EMA moving more than half the threshold band away from baseline in
  // either direction — rising suggests bearing wear, falling suggests prime/flow loss.
  const float drift_band = steady * (threshold_pct / 200.0f);
  const bool drifting = std::fabs(baseline.drift_ema - steady) > drift_band;

  // Live spread vs. the learned baseline stdev (Welford, accumulated during learning).
  // Widening spread is often the earliest sign of trouble, well before the mean moves.
  const float abs_dev = std::fabs(deviation);
  spread_ema = EMA_SPREAD_ALPHA * abs_dev + (1.0f - EMA_SPREAD_ALPHA) * spread_ema;
  const uint32_t var_n = baseline.sample_count;
  const float baseline_stdev = (var_n > 1) ? std::sqrt(baseline.var_m2 / static_cast<float>(var_n - 1)) : 0.0f;
  const bool variance_spike = baseline_stdev > 0.0f && spread_ema > baseline_stdev * ANOMALY_VARIANCE_MULTIPLIER;

  // At most one reason per sample, in this order: once one asserts the anomaly the others see
  // it latched and stay quiet.
  if (out_of_band) {
    if (oob_streak < 0xFF)
      oob_streak++;
    if (oob_streak >= ANOMALY_DEBOUNCE_SAMPLES && !detected) {
      detected = true;
      verdict.reason = deviation > 0.0f ? "CURRENT_HIGH" : "CURRENT_LOW";
    }
  } else {
    oob_streak = 0;
  }

  if (drifting && !detected) {
    detected = true;
    verdict.reason = "BASELINE_DRIFT";
  }

  if (variance_spike && !detected) {
    detected = true;
    verdict.reason = "VARIANCE_SPIKE";
  }

  // Explicit clear: only once current is back within the tighter hysteresis band AND
  // long-term drift and live spread have also subsided. Keeps the binary sensor meaning
  // "anomalous right now" rather than "was anomalous at some point since turn-on".
  verdict.clear = std::fabs(deviation) <= clear_band && !drifting && !variance_spike;
  return verdict;
}

bool fold_startup_peak(AnomalyBaseline &baseline, float peak, bool detected) {
  bool no_spike = false;
  if (baseline.startup_runs == 0 || baseline.startup_peak == 0.0f) {
    baseline.startup_peak = peak;
    baseline.startup_runs = 1;
  } else {
    // Compare against the reference as it stood entering this run, before this run's own
    // sample gets folded in below — otherwise a low peak would dilute the average it's
    // being checked against.
    if (baseline.startup_runs >= ANOMALY_MIN_STARTUP_RUNS && peak < baseline.startup_peak * 0.5f && !detected)
      no_spike = true;
    if (baseline.startup_runs < 10) {
      // Average the first 10 runs to establish a stable inrush reference.
      baseline.startup_peak = (baseline.startup_peak * baseline.startup_runs + peak) / (baseline.startup_runs + 1);
      baseline.startup_runs++;
    }
  }
  return no_spike;
}

// ── Heater ─────────────────────────────────────────────────────────────────────

bool heater_should_heat(bool active, float temperature, float target, float deadband, float overrun) {
  if (active) {
    // Running: turn off once temperature reaches target + overrun.
    return !(temperature >= target + overrun);
  }
  // Idle: turn on once temperature drops to target - deadband.
  return temperature <= target - deadband;
}

float to_celsius(float value, bool fahrenheit) { return fahrenheit ? (value - 32.0f) * (5.0f / 9.0f) : value; }

}  // namespace esphome::pool_controller
