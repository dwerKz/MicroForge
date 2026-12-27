/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MICROFORGE_VIRT_GPIO_CORE_H
#define _MICROFORGE_VIRT_GPIO_CORE_H

#include <linux/types.h>
#include <linux/errno.h>

#define MF_MAX_GPIOS		32U
#define MF_DEFAULT_GPIOS	8U

static inline int mfgpio_validate_ngpios(u32 ngpios)
{
	if (ngpios == 0 || ngpios > MF_MAX_GPIOS)
		return -EINVAL;
	return 0;
}

static inline unsigned long mfgpio_pin_mask(u32 ngpios)
{
	if (ngpios >= 32U)
		return 0xffffffffUL;
	return (1UL << ngpios) - 1UL;
}

#endif
