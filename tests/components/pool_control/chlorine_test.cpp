#include <gtest/gtest.h>

#include <cmath>

#include "sensor/chlorine_core.h"

namespace esphome::pool_control::testing {

// The constants of the model as chlorine_core.cpp has them, for the hand calculations:
//   K1 = 0.17009 ppm   HClCy- <-> H2Cy- + HOCl   (10^-5.62 mol/L as Cl2)
//   K2 = 2.1912 ppm    Cl2Cy- <-> HClCy- + HOCl  (10^-4.51 mol/L as Cl2)
//   1 ppm of cyanuric acid holds 0.54936 ppm of chlorine
//   pKa of HOCl at 25 °C = 3000 / 298.15 - 10.0686 + 0.0253 * 298.15 = 7.5366

/// The default model with the given cyanuric acid.
static ChlorineModel stabilized(float cyanuric_acid) {
  ChlorineModel model;
  model.cyanuric_acid = cyanuric_acid;
  return model;
}

static float estimate(float orp, float ph, float cyanuric_acid = 0.0f, float temperature = 25.0f) {
  return estimate_free_chlorine(orp, ph, temperature, stabilized(cyanuric_acid));
}

// ── The pKa of hypochlorous acid ─────────────────────────────────────────────

TEST(Chlorine, PkaFollowsMorris) {
  // 3000 / 298.15 = 10.0620, 0.0253 * 298.15 = 7.5432: 10.0620 - 10.0686 + 7.5432
  EXPECT_NEAR(hocl_pka(25.0f), 7.5366f, 0.001f);
  // 3000 / 293.15 = 10.2337, 0.0253 * 293.15 = 7.4167
  EXPECT_NEAR(hocl_pka(20.0f), 7.5818f, 0.001f);
  // 3000 / 308.15 = 9.7355, 0.0253 * 308.15 = 7.7962
  EXPECT_NEAR(hocl_pka(35.0f), 7.4631f, 0.001f);
}

// ── Spot values ──────────────────────────────────────────────────────────────

TEST(Chlorine, UnstabilizedWaterAtTheReference) {
  // At the reference ORP the HOCl is 0.1 ppm. At pH 7.5 and 25 °C,
  // OCl- / HOCl = 10^(7.5 - 7.5366) = 0.9192, so free chlorine = 0.1 * 1.9192.
  EXPECT_NEAR(estimate(700.0f, 7.5f), 0.1919f, 0.001f);
}

TEST(Chlorine, UnstabilizedWaterOneDecadeUp) {
  // One slope (80 mV) above the reference the HOCl is 1 ppm. At pH 7.2,
  // 10^(7.2 - 7.5366) = 0.4606, so free chlorine = 1.4606.
  EXPECT_NEAR(estimate(780.0f, 7.2f), 1.4606f, 0.005f);
}

TEST(Chlorine, StabilizedWater) {
  // 40 mV below the reference: HOCl = 0.1 * 10^-0.5 = 0.031623 ppm. At pH 7.5, 25 °C:
  //   unbound = 0.031623 * 1.9192                       = 0.06069
  //   a = 0.031623 / 0.17009                            = 0.18592
  //   b = 0.18592 * 0.031623 / 2.1912                   = 0.002683
  //   H3Cy / H2Cy- = 10^(6.94 - 7.5)                    = 0.27542
  //   bound = 30 * 0.54936 * (0.18592 + 2 * 0.002683) / (0.27542 + 1 + 0.18592 + 0.002683)
  //         = 16.481 * 0.19129 / 1.46402                = 2.1533
  EXPECT_NEAR(estimate(660.0f, 7.5f, 30.0f), 2.2140f, 0.01f);
}

TEST(Chlorine, HeavilyStabilizedWarmWater) {
  // 80 mV below the reference: HOCl = 0.01 ppm. At pH 7.6 and 28 °C the pKa is
  // 3000 / 301.15 - 10.0686 + 0.0253 * 301.15 = 7.5124:
  //   unbound = 0.01 * (1 + 10^(7.6 - 7.5124))          = 0.02224
  //   a = 0.01 / 0.17009 = 0.058792, b = 0.058792 * 0.01 / 2.1912 = 0.000268
  //   bound = 80 * 0.54936 * (0.058792 + 0.000537) / (10^-0.66 + 1 + 0.058792 + 0.000268)
  //         = 43.949 * 0.059329 / 1.27784               = 2.0405
  EXPECT_NEAR(estimate(620.0f, 7.6f, 80.0f, 28.0f), 2.0627f, 0.01f);
}

// ── The shape of the model ───────────────────────────────────────────────────

TEST(Chlorine, RisesWithOrp) {
  for (float cyanuric_acid : {0.0f, 30.0f, 100.0f}) {
    float last = 0.0f;
    for (float orp = 400.0f; orp <= 760.0f; orp += 10.0f) {
      const float now = estimate(orp, 7.5f, cyanuric_acid);
      // Strictly, until the estimate reaches the maximum and stays there
      if (now < MAX_FREE_CHLORINE) {
        EXPECT_GT(now, last) << "ORP " << orp << " mV, CYA " << cyanuric_acid << " ppm";
      } else {
        EXPECT_GE(now, last);
      }
      last = now;
    }
  }
}

TEST(Chlorine, OneSlopeIsTenTimesTheHypochlorousAcid) {
  // With no stabilizer free chlorine is proportional to HOCl
  EXPECT_NEAR(estimate(730.0f, 7.5f) / estimate(650.0f, 7.5f), 10.0f, 0.01f);
}

TEST(Chlorine, SameOrpAtHigherPhMeansMoreChlorine) {
  // The ORP fixes the HOCl. At a higher pH more of the chlorine is hypochlorite, which the
  // probe does not see, so the same reading stands for more chlorine.
  // pH 7.0: 0.1 * (1 + 10^-0.5366) = 0.1291. pH 8.0: 0.1 * (1 + 10^0.4634) = 0.3906.
  EXPECT_NEAR(estimate(700.0f, 7.0f), 0.1291f, 0.001f);
  EXPECT_NEAR(estimate(700.0f, 8.0f), 0.3906f, 0.001f);
  // With stabilizer too: more of the cyanuric acid is the cyanurate that binds chlorine
  EXPECT_GT(estimate(660.0f, 7.8f, 30.0f), estimate(660.0f, 7.2f, 30.0f));
}

TEST(Chlorine, StabilizerMeansFarMoreChlorineForTheSameOrp) {
  const float none = estimate(660.0f, 7.5f, 0.0f);
  const float some = estimate(660.0f, 7.5f, 30.0f);
  const float more = estimate(660.0f, 7.5f, 60.0f);
  // 0.06069 without, as in StabilizedWater
  EXPECT_NEAR(none, 0.0607f, 0.001f);
  EXPECT_GT(some, 30.0f * none);
  // The bound chlorine is proportional to the stabilizer: 0.06069 + 2 * 2.1533
  EXPECT_NEAR(more, 4.3673f, 0.02f);
}

TEST(Chlorine, WarmerWaterMeansSlightlyMoreChlorine) {
  // The pKa falls as the water warms, so less of the unbound chlorine is HOCl.
  // 10 °C: pKa 7.6902, 0.1 * (1 + 10^-0.1902) = 0.1645
  // 35 °C: pKa 7.4631, 0.1 * (1 + 10^0.0369)  = 0.2089
  EXPECT_NEAR(estimate(700.0f, 7.5f, 0.0f, 10.0f), 0.1645f, 0.001f);
  EXPECT_NEAR(estimate(700.0f, 7.5f, 0.0f, 35.0f), 0.2089f, 0.001f);
  // With stabilizer nearly all the chlorine is bound, and the model has no temperature
  // term for that, so the correction is very small: 2.2140 at 25 °C, 2.2194 at 35 °C.
  const float cool = estimate(660.0f, 7.5f, 30.0f, 25.0f);
  const float warm = estimate(660.0f, 7.5f, 30.0f, 35.0f);
  EXPECT_GT(warm, cool);
  EXPECT_LT(warm, cool * 1.01f);
}

// ── Calibration ──────────────────────────────────────────────────────────────

TEST(Chlorine, ReferenceOrpShiftsTheCurve) {
  ChlorineModel model = stabilized(30.0f);
  model.reference_orp = 720.0f;
  // A probe that reads 20 mV higher in the same water gives the same estimate
  EXPECT_NEAR(estimate_free_chlorine(680.0f, 7.5f, 25.0f, model), estimate(660.0f, 7.5f, 30.0f), 0.001f);
}

TEST(Chlorine, SlopeSetsHowFastTheEstimateChanges) {
  ChlorineModel steep;
  steep.slope = 40.0f;
  // At the reference the slope makes no difference
  EXPECT_NEAR(estimate_free_chlorine(700.0f, 7.5f, 25.0f, steep), estimate(700.0f, 7.5f), 0.0001f);
  // 40 mV above it is one decade with this slope: 1 ppm of HOCl, 1.9192 ppm of chlorine
  EXPECT_NEAR(estimate_free_chlorine(740.0f, 7.5f, 25.0f, steep), 1.9192f, 0.005f);
}

TEST(Chlorine, CalibrationFromATestKitReading) {
  // The README's procedure: the kit reads 3.0 ppm while the estimate is some other value,
  // so the reference moves by slope * log10(estimate / kit).
  ChlorineModel model = stabilized(40.0f);
  const float before = estimate_free_chlorine(672.0f, 7.4f, 27.0f, model);
  model.reference_orp += model.slope * std::log10(before / 3.0f);
  // Not exact, because bound chlorine is not quite proportional to HOCl, but close
  EXPECT_NEAR(estimate_free_chlorine(672.0f, 7.4f, 27.0f, model), 3.0f, 0.15f);
}

// ── Limits ───────────────────────────────────────────────────────────────────

TEST(Chlorine, HighOrpIsClampedToTheMaximum) {
  // 750 mV with 30 ppm of stabilizer works out to 14.2 ppm; 850 mV to 43 ppm
  EXPECT_NEAR(estimate(750.0f, 7.5f, 30.0f), 14.18f, 0.1f);
  EXPECT_EQ(estimate(850.0f, 7.5f, 30.0f), MAX_FREE_CHLORINE);
  EXPECT_EQ(estimate(MAX_ORP, 7.5f, 0.0f), MAX_FREE_CHLORINE);
}

TEST(Chlorine, ExtremeModelDoesNotOverflow) {
  ChlorineModel model = stabilized(300.0f);
  model.reference_orp = 300.0f;
  model.slope = 1.0f;
  // 10^700 ppm of HOCl is not a float
  EXPECT_EQ(estimate_free_chlorine(MAX_ORP, 7.5f, 25.0f, model), MAX_FREE_CHLORINE);
  model.reference_orp = 1000.0f;
  EXPECT_EQ(estimate_free_chlorine(MIN_ORP, 7.5f, 25.0f, model), 0.0f);
}

TEST(Chlorine, LowOrpIsNearlyZeroAndNeverNegative) {
  const float low = estimate(MIN_ORP, 7.5f, 100.0f);
  EXPECT_GE(low, 0.0f);
  EXPECT_LT(low, 0.001f);
}

TEST(Chlorine, MissingReadingGivesNoEstimate) {
  EXPECT_TRUE(std::isnan(estimate(NAN, 7.5f)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, NAN)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 7.5f, 0.0f, NAN)));
  EXPECT_TRUE(std::isnan(estimate(INFINITY, 7.5f)));
}

TEST(Chlorine, ImplausibleReadingGivesNoEstimate) {
  EXPECT_TRUE(std::isnan(estimate(-50.0f, 7.5f)));
  EXPECT_TRUE(std::isnan(estimate(1000.5f, 7.5f)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 5.9f)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 9.1f)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 7.5f, 0.0f, -1.0f)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 7.5f, 0.0f, 46.0f)));
  // The limits themselves are accepted
  EXPECT_FALSE(std::isnan(estimate(MIN_ORP, MIN_PH, 0.0f, MIN_WATER_TEMPERATURE)));
  EXPECT_FALSE(std::isnan(estimate(MAX_ORP, MAX_PH, 0.0f, MAX_WATER_TEMPERATURE)));
}

TEST(Chlorine, UnusableModelGivesNoEstimate) {
  ChlorineModel model;
  model.slope = 0.0f;
  EXPECT_TRUE(std::isnan(estimate_free_chlorine(700.0f, 7.5f, 25.0f, model)));
  model.slope = -80.0f;
  EXPECT_TRUE(std::isnan(estimate_free_chlorine(700.0f, 7.5f, 25.0f, model)));
  model = ChlorineModel();
  model.reference_orp = NAN;
  EXPECT_TRUE(std::isnan(estimate_free_chlorine(700.0f, 7.5f, 25.0f, model)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 7.5f, -1.0f)));
  EXPECT_TRUE(std::isnan(estimate(700.0f, 7.5f, NAN)));
}

}  // namespace esphome::pool_control::testing
