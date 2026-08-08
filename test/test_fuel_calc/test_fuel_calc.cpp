// Host-side tests, no hardware needed: `pio test -e native`
#include <unity.h>

#include "fuel_calc.h"
#include "pids.h"

void setUp(void) {}
void tearDown(void) {}

// Worked example from ../obd2/CLAUDE.md section 7:
// MAF 6 g/s @ 90 km/h -> L/h ~= 1.97, km/L ~= 45.7
void test_worked_example(void) {
  const double lph = FuelCalc::litersPerHour(6.0);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 1.97, lph);

  const double kml = FuelCalc::kmPerLiter(6.0, 90);
  TEST_ASSERT_FLOAT_WITHIN(0.1, 45.7, kml);
}

void test_idle_guard_zero_speed(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, FuelCalc::kmPerLiter(6.0, 0));
}

void test_idle_guard_zero_lph(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, FuelCalc::kmPerLiter(0.0, 90));
}

void test_speed_density_estimate_positive(void) {
  // Rough sanity check: cruise-ish MAP/RPM/IAT should yield a plausible g/s,
  // not zero and not absurd.
  const double maf = FuelCalc::mafFromSpeedDensity(/*mapKpa=*/40, /*rpm=*/2000,
                                                     /*iatC=*/25);
  TEST_ASSERT_TRUE(maf > 0.0);
  TEST_ASSERT_TRUE(maf < 50.0);
}

void test_pid_parse_speed(void) {
  PidReply r;
  const bool ok = PidReply::parse("41 0D 3C\r\r>", 0x0D, r);
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL_INT(0x3C, Pids::decodeSpeed(r));  // 60 km/h
}

void test_pid_parse_maf(void) {
  PidReply r;
  const bool ok = PidReply::parse("41 10 1A F8", 0x10, r);
  TEST_ASSERT_TRUE(ok);
  // A=0x1A(26) B=0xF8(248) -> (256*26+248)/100 = 69.04 g/s
  TEST_ASSERT_FLOAT_WITHIN(0.001, 69.04, Pids::decodeMaf(r));
}

void test_pid_parse_no_data_returns_false(void) {
  PidReply r;
  TEST_ASSERT_FALSE(PidReply::parse("NO DATA", 0x0D, r));
}

void test_pid_parse_wrong_pid_returns_false(void) {
  PidReply r;
  // Reply is for PID 0C but we asked for 0D.
  TEST_ASSERT_FALSE(PidReply::parse("41 0C 1A F8", 0x0D, r));
}

int main(int argc, char** argv) {
  UNITY_BEGIN();
  RUN_TEST(test_worked_example);
  RUN_TEST(test_idle_guard_zero_speed);
  RUN_TEST(test_idle_guard_zero_lph);
  RUN_TEST(test_speed_density_estimate_positive);
  RUN_TEST(test_pid_parse_speed);
  RUN_TEST(test_pid_parse_maf);
  RUN_TEST(test_pid_parse_no_data_returns_false);
  RUN_TEST(test_pid_parse_wrong_pid_returns_false);
  return UNITY_END();
}
