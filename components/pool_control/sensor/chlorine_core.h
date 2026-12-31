#pragma once

// The chemistry behind the estimated free chlorine sensor. Nothing in this file or in
// chlorine_core.cpp includes an ESPHome header, so it is unit tested on a desktop (see
// tests/components/pool_control/chlorine_test.cpp).
//
// The result is an estimate for a person to look at. Nothing may use it to control equipment.

namespace esphome::pool_control {

/// What the estimate needs to know besides the readings. The first two describe the ORP
/// probe and are the calibration; the defaults are nominal figures, not measured constants.
struct ChlorineModel {
  /// The ORP in mV that the probe reads in water with REFERENCE_HOCL of hypochlorous acid.
  float reference_orp{700.0f};
  /// How many mV the ORP rises for every tenfold increase of hypochlorous acid.
  float slope{80.0f};
  /// Cyanuric acid (stabilizer) in ppm, from a test kit. It cannot be measured here.
  float cyanuric_acid{0.0f};
};

/// The hypochlorous acid concentration, in ppm as Cl2, at ChlorineModel::reference_orp.
inline constexpr float REFERENCE_HOCL = 0.1f;
/// The water temperature in °C assumed when there is no temperature sensor.
inline constexpr float DEFAULT_WATER_TEMPERATURE = 25.0f;
/// The highest estimate given, in ppm. A result at this limit means "off the scale".
inline constexpr float MAX_FREE_CHLORINE = 20.0f;

// Readings outside these are a failed or uncalibrated probe, or water the model does not
// describe, and give no estimate.
inline constexpr float MIN_ORP = 0.0f;
inline constexpr float MAX_ORP = 1000.0f;
inline constexpr float MIN_PH = 6.0f;
inline constexpr float MAX_PH = 9.0f;
inline constexpr float MIN_WATER_TEMPERATURE = 0.0f;
inline constexpr float MAX_WATER_TEMPERATURE = 45.0f;

/// The pKa of hypochlorous acid at a water temperature in °C.
float hocl_pka(float temperature);

/// Estimates free chlorine in ppm (mg/L as Cl2) from an ORP in mV, a pH and a water
/// temperature in °C. Returns NaN when a reading is NaN or outside the limits above, or the
/// model is unusable (slope not positive, cyanuric acid negative or NaN). Otherwise the
/// result is between 0 and MAX_FREE_CHLORINE.
float estimate_free_chlorine(float orp, float ph, float temperature, const ChlorineModel &model);

}  // namespace esphome::pool_control
