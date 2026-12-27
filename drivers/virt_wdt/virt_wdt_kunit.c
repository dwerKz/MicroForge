// SPDX-License-Identifier: GPL-2.0-only
#include <kunit/test.h>
#include "virt_wdt_core.h"

static void test_wdt_bounds(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, 0, mfwdt_validate_bounds(1, 120));
	KUNIT_EXPECT_EQ(test, -EINVAL, mfwdt_validate_bounds(0, 120));
	KUNIT_EXPECT_EQ(test, -EINVAL, mfwdt_validate_bounds(60, 60));
	KUNIT_EXPECT_EQ(test, -EINVAL, mfwdt_validate_bounds(1, 4000));
}

static void test_wdt_clamp(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, 5U, mfwdt_clamp_default(1, 5, 60));
	KUNIT_EXPECT_EQ(test, 30U, mfwdt_clamp_default(30, 5, 60));
	KUNIT_EXPECT_EQ(test, 60U, mfwdt_clamp_default(120, 5, 60));
}

static struct kunit_case virt_wdt_cases[] = {
	KUNIT_CASE(test_wdt_bounds),
	KUNIT_CASE(test_wdt_clamp),
	{}
};

static struct kunit_suite virt_wdt_suite = {
	.name = "microforge_virt_wdt",
	.test_cases = virt_wdt_cases,
};
kunit_test_suite(virt_wdt_suite);

MODULE_LICENSE("GPL");
