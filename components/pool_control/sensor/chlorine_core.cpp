#include "chlorine_core.h"

#include <cmath>

// How free chlorine is estimated from ORP, pH, temperature and cyanuric acid (CYA).
//
// An ORP probe in a chlorinated pool responds to hypochlorous acid (HOCl), the active form
// of chlorine, and hardly at all to the rest of what a test kit counts as free chlorine:
// hypochlorite (OCl-) and the chlorine bound to cyanuric acid. So the estimate takes three
// steps, each of which can be worked out directly, with no iteration:
//
// 1. ORP to HOCl. The response is taken as logarithmic, the form of the Nernst equation:
//
//      HOCl = REFERENCE_HOCL * 10 ^ ((ORP - reference_orp) / slope)
//
//    This step has no constants that can be taken from the literature. The ideal two-electron
//    Nernst slope is 2.303 RT / 2F, about 30 mV per tenfold change of HOCl at 25 °C, but
//    ORP electrodes in pool water are reported to respond several times more steeply,
//    differently for each make of probe, and two probes in the same water can read tens of
//    mV apart. Those reports are analyses of probe makers' tables, not peer-reviewed work.
//    The default slope (80 mV) and reference (700 mV at 0.1 ppm of HOCl) are therefore
//    nominal, round figures of the right order, and both are configuration. With this slope
//    an error of 24 mV in the ORP or the reference doubles or halves the result. The slope
//    is not corrected for temperature.
//
// 2. HOCl to unbound chlorine. HOCl <-> H+ + OCl-, so
//
//      HOCl + OCl- = HOCl * (1 + 10 ^ (pH - pKa))
//
//    with the pKa from Morris's fit to his measurements from 5 to 35 °C:
//    pKa = 3000 / T - 10.0686 + 0.0253 T, T in kelvin, which is 7.54 at 25 °C.
//    J. C. Morris, "The Acid Ionization Constant of HOCl from 5 to 35°", J. Phys. Chem. 70
//    (1966), 3798-3805. This is the only place the temperature enters.
//
// 3. HOCl to chlorine bound to cyanuric acid. Of the twelve equilibria of the chlorinated
//    isocyanurates measured by O'Brien, Morris and Butler ("Equilibria in Aqueous Solutions
//    of Chlorinated Isocyanurate", in Rubin (ed.), Chemistry of Water Supply, Treatment and
//    Distribution, 1974), three dominate at pool pH. With Cy for the cyanurate ring, and
//    their constants at 25 °C adjusted to zero ionic strength as quoted by Falk et al.,
//    "Assessing the Impact of Cyanuric Acid on Bather's Risk of Gastrointestinal Illness at
//    Swimming Pools", Water 11 (2019), 1314:
//
//      H3Cy            <-> H2Cy-  + H+      pK 6.94
//      HClCy- + H2O    <-> H2Cy-  + HOCl    pK 5.62
//      Cl2Cy- + H2O    <-> HClCy- + HOCl    pK 4.51
//
//    Relative to H2Cy-, the four species are then 10^(6.94 - pH), 1, a and b, where
//    a = HOCl / K(5.62) and b = a * HOCl / K(4.51), and they carry 0, 0, 1 and 2 chlorine:
//
//      bound = CYA * (a + 2b) / (10 ^ (6.94 - pH) + 1 + a + b)
//
//    This is an approximation. It leaves out the other chlorinated species, which matter
//    below pool pH and when there is more chlorine than cyanuric acid; it uses the 25 °C
//    constants at every temperature; and it ignores ionic strength. To show the size of the
//    effect: with 30 ppm of CYA at pH 7.5, 2.2 ppm of free chlorine has the HOCl, and so
//    the ORP, of 0.06 ppm with no CYA.
//
// Free chlorine is the sum of 2 and 3. Everything is in ppm (mg/L) as Cl2, the unit of a
// test kit, so the equilibrium constants above are converted from mol/L with the molar mass
// of Cl2 (70.906 g/mol), and the CYA from ppm of cyanuric acid (129.07 g/mol).

namespace esphome::pool_control {

// 10^-5.62 mol/L * 70906 mg/mol
static constexpr float K_HCLCY = 0.17009f;
// 10^-4.51 mol/L * 70906 mg/mol
static constexpr float K_CL2CY = 2.1912f;
static constexpr float PK_H3CY = 6.94f;
// 70.906 / 129.07: 1 ppm of cyanuric acid can hold this many ppm of chlorine, one per ring
static constexpr float CYA_AS_CL2 = 0.54936f;
static constexpr float KELVIN = 273.15f;

// False for NaN as well
static bool within(float value, float low, float high) { return value >= low && value <= high; }

float hocl_pka(float temperature) {
  const float kelvin = temperature + KELVIN;
  return 3000.0f / kelvin - 10.0686f + 0.0253f * kelvin;
}

float estimate_free_chlorine(float orp, float ph, float temperature, const ChlorineModel &model) {
  if (!within(orp, MIN_ORP, MAX_ORP) || !within(ph, MIN_PH, MAX_PH) ||
      !within(temperature, MIN_WATER_TEMPERATURE, MAX_WATER_TEMPERATURE)) {
    return NAN;
  }
  // The comparisons are written so that NaN fails them
  if (!(model.slope > 0.0f) || !(model.cyanuric_acid >= 0.0f) || std::isnan(model.reference_orp))
    return NAN;

  const float hocl = REFERENCE_HOCL * std::pow(10.0f, (orp - model.reference_orp) / model.slope);
  // Free chlorine is at least the HOCl. Stopping here also keeps the squared term below finite.
  if (!(hocl < MAX_FREE_CHLORINE))
    return MAX_FREE_CHLORINE;

  const float unbound = hocl * (1.0f + std::pow(10.0f, ph - hocl_pka(temperature)));

  const float a = hocl / K_HCLCY;
  const float b = a * hocl / K_CL2CY;
  const float bound =
      model.cyanuric_acid * CYA_AS_CL2 * (a + 2.0f * b) / (std::pow(10.0f, PK_H3CY - ph) + 1.0f + a + b);

  return std::fmin(unbound + bound, MAX_FREE_CHLORINE);
}

}  // namespace esphome::pool_control
