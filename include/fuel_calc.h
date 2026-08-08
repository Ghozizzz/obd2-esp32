#pragma once

// Fuel-economy math derived from MAF.
// Ported line-for-line from ../obd2/lib/fuel_calc.dart — keep the two in sync
// if the constants ever get tuned.
//
// fuel mass flow = MAF / AFR        (g/s of fuel)
// fuel vol flow  = mass / density   (L/s) -> *3600 -> L/h
// economy        = speed / (L/h)    (km per L)
namespace FuelCalc {

constexpr double kAfr = 14.7;       // gasoline stoichiometric ratio
constexpr double kDensity = 745.0;  // g/L, typical gasoline

// Speed-density constants for Nissan QR25DE (X-Trail T31 2.5L).
constexpr double kDisplacementL = 2.488;  // engine displacement, L
constexpr double kVe = 0.85;              // volumetric efficiency estimate
constexpr double kMolarMassAir = 28.97;   // g/mol
constexpr double kRGas = 8.314;           // J/(mol*K)

// Liters per hour from MAF (g/s).
double litersPerHour(double mafGs);

// Speed-density airflow estimate (g/s) when the ECU has no MAF sensor.
// Derived from the ideal gas law for a 4-stroke (two revs per intake cycle):
//   air mass/cycle = (MAP * VE * disp * MM_air) / (R * IAT_K)
//   cycles/sec     = RPM / 60 / 2
// -> g/s = MAP_Pa * VE * disp_m3 * MM_air * RPM / (R * IAT_K * 120)
double mafFromSpeedDensity(int mapKpa, int rpm, int iatC);

// Instantaneous km/L. At standstill (speed 0) economy is undefined -> 0.0
// so the HUD shows "0.0" rather than infinity while idling.
double kmPerLiter(double mafGs, int speedKmh);

}  // namespace FuelCalc
