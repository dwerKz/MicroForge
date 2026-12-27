// SPDX-License-Identifier: GPL-2.0-only
#include <kunit/test.h>
#include "virt_gpio_core.h"

static void test_ngpios_validation(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, -EINVAL, mfgpio_validate_ngpios(0));
	KUNIT_EXPECT_EQ(test, 0, mfgpio_validate_ngpios(8));
	KUNIT_EXPECT_EQ(test, 0, mfgpio_validate_ngpios(32));
	KUNIT_EXPECT_EQ(test, -EINVAL, mfgpio_validate_ngpios(33));
}

static void test_pin_mask(struct kunit *test)
{
	KUNIT_EXPECT_EQ(test, 0x0fUL, mfgpio_pin_mask(4));
	KUNIT_EXPECT_EQ(test, 0xffUL, mfgpio_pin_mask(8));
	KUNIT_EXPECT_EQ(test, 0xffffffffUL, mfgpio_pin_mask(32));
}

static struct kunit_case virt_gpio_cases[] = {
	KUNIT_CASE(test_ngpios_validation),
	KUNIT_CASE(test_pin_mask),
	{}
};

static struct kunit_suite virt_gpio_suite = {
	.name = "microforge_virt_gpio",
	.test_cases = virt_gpio_cases,
};
kunit_test_suite(virt_gpio_suite);

MODULE_LICENSE("GPL");
