// SPDX-License-Identifier: GPL-2.0-only
#include <kunit/test.h>
#include "virt_temp_core.h"

static void test_interval_validation(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, 0, mftemp_validate_interval_ms(100));
	KUNIT_EXPECT_EQ(test, 0, mftemp_validate_interval_ms(1000));
	KUNIT_EXPECT_EQ(test, 0, mftemp_validate_interval_ms(60000));
	KUNIT_EXPECT_EQ(test, -EINVAL, mftemp_validate_interval_ms(0));
	KUNIT_EXPECT_EQ(test, -EINVAL, mftemp_validate_interval_ms(99));
	KUNIT_EXPECT_EQ(test, -EINVAL, mftemp_validate_interval_ms(60001));
}

static void test_threshold_validation(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, 0, mftemp_validate_thresholds(-40000, 65000, 85000));
	KUNIT_EXPECT_EQ(test, -EINVAL, mftemp_validate_thresholds(50000, 50000, 85000));
	KUNIT_EXPECT_EQ(test, -EINVAL, mftemp_validate_thresholds(10000, 90000, 80000));
	KUNIT_EXPECT_EQ(test, -ERANGE, mftemp_validate_thresholds(-50000, 65000, 85000));
}

static void test_alarm_eval(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, (u32)MFTEMP_ALARM_NONE,
			mftemp_eval_alarm(25000, 0, 65000, 85000));
	KUNIT_EXPECT_EQ(test, (u32)MFTEMP_ALARM_LOW,
			mftemp_eval_alarm(-5000, 0, 65000, 85000));
	KUNIT_EXPECT_EQ(test, (u32)MFTEMP_ALARM_WARN,
			mftemp_eval_alarm(70000, 0, 65000, 85000));
	KUNIT_EXPECT_EQ(test, (u32)(MFTEMP_ALARM_WARN | MFTEMP_ALARM_CRIT),
			mftemp_eval_alarm(90000, 0, 65000, 85000));
}

static void test_waveforms(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, 25000, mftemp_compute_wave_mc(MFTEMP_MODE_STATIC, 25000, 7));
	KUNIT_EXPECT_EQ(test, 30000, mftemp_compute_wave_mc(MFTEMP_MODE_SINE, 25000, 4));
	KUNIT_EXPECT_EQ(test, 20000, mftemp_compute_wave_mc(MFTEMP_MODE_SINE, 25000, 12));
	KUNIT_EXPECT_EQ(test, 25000 + 5000, mftemp_compute_wave_mc(MFTEMP_MODE_RAMP, 25000, 5));
	KUNIT_EXPECT_EQ(test, MFTEMP_ABS_MAX_MC,
			mftemp_compute_wave_mc(MFTEMP_MODE_RAMP, 124000, 10));
}

static struct kunit_case virt_temp_cases[] = {
	KUNIT_CASE(test_interval_validation),
	KUNIT_CASE(test_threshold_validation),
	KUNIT_CASE(test_alarm_eval),
	KUNIT_CASE(test_waveforms),
	{}
};

static struct kunit_suite virt_temp_suite = {
	.name = "microforge_virt_temp",
	.test_cases = virt_temp_cases,
};
kunit_test_suite(virt_temp_suite);

MODULE_LICENSE("GPL");
