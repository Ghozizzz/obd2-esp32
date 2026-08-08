#include "fuel_calc.h"

namespace FuelCalc {

double litersPerHour(double mafGs) {
  return mafGs * 3600.0 / (kAfr * kDensity);
}

double mafFromSpeedDensity(int mapKpa, int rpm, int iatC) {
  const double iatK = iatC + 273.15;
  const double mapPa = mapKpa * 1000.0;
  const double dispM3 = kDisplacementL / 1000.0;  // L -> m^3
  if (iatK <= 0 || rpm <= 0) return 0.0;
  return mapPa * kVe * dispM3 * kMolarMassAir * rpm / (kRGas * iatK * 120.0);
}

double kmPerLiter(double mafGs, int speedKmh) {
  if (speedKmh <= 0) return 0.0;
  const double lph = litersPerHour(mafGs);
  if (lph <= 0) return 0.0;
  return static_cast<double>(speedKmh) / lph;
}

}  // namespace FuelCalc
