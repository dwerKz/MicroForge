/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MICROFORGE_VIRT_WDT_CORE_H
#define _MICROFORGE_VIRT_WDT_CORE_H

#include <linux/types.h>
#include <linux/errno.h>

static inline int mfwdt_validate_bounds(u32 min_to, u32 max_to)
{
	if (min_to == 0 || min_to >= max_to || max_to > 3600U)
		return -EINVAL;
	return 0;
}

static inline u32 mfwdt_clamp_default(u32 def_to, u32 min_to, u32 max_to)
{
	if (def_to < min_to)
		return min_to;
	if (def_to > max_to)
		return max_to;
	return def_to;
}

#endif
