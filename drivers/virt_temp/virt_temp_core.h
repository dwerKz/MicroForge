/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MICROFORGE_VIRT_TEMP_CORE_H
#define _MICROFORGE_VIRT_TEMP_CORE_H

#include <linux/types.h>
#include <linux/errno.h>
#include "../include/uapi/mftemp_uapi.h"

/* Pure calculation and validation helpers shared with KUnit tests */
static inline int mftemp_validate_interval_ms(u32 interval_ms)
{
	if (interval_ms < MFTEMP_MIN_INTERVAL_MS || interval_ms > MFTEMP_MAX_INTERVAL_MS)
		return -EINVAL;
	return 0;
}

static inline int mftemp_validate_temp_mc(s32 temp_mc)
{
	if (temp_mc < MFTEMP_ABS_MIN_MC || temp_mc > MFTEMP_ABS_MAX_MC)
		return -ERANGE;
	return 0;
}

static inline int mftemp_validate_thresholds(s32 min_mc, s32 warn_mc, s32 crit_mc)
{
	if (mftemp_validate_temp_mc(min_mc) ||
	    mftemp_validate_temp_mc(warn_mc) ||
	    mftemp_validate_temp_mc(crit_mc))
		return -ERANGE;
	if (!(min_mc < warn_mc && warn_mc < crit_mc))
		return -EINVAL;
	return 0;
}

static inline u32 mftemp_eval_alarm(s32 temp_mc, s32 min_mc, s32 warn_mc, s32 crit_mc)
{
	u32 flags = MFTEMP_ALARM_NONE;

	if (temp_mc < min_mc)
		flags |= MFTEMP_ALARM_LOW;
	if (temp_mc >= warn_mc)
		flags |= MFTEMP_ALARM_WARN;
	if (temp_mc >= crit_mc)
		flags |= MFTEMP_ALARM_CRIT;
	return flags;
}

/* Deterministic integer waveform (no floating point in kernel space) */
static inline s32 mftemp_compute_wave_mc(u32 mode, s32 base_mc, u64 tick)
{
	static const s8 sine_lut[16] = {
		0, 38, 71, 92, 100, 92, 71, 38,
		0, -38, -71, -92, -100, -92, -71, -38
	};
	s32 delta = 0;
	s32 result;

	switch (mode) {
	case MFTEMP_MODE_STATIC:
		delta = 0;
		break;
	case MFTEMP_MODE_SINE:
		/* +/- 5.0 C swing across 16 steps */
		delta = (s32)sine_lut[tick & 0x0f] * 50;
		break;
	case MFTEMP_MODE_RAMP:
		/* 0 .. +15.0 C sawtooth across 16 steps */
		delta = (s32)(tick & 0x0f) * 1000;
		break;
	default:
		delta = 0;
		break;
	}

	result = base_mc + delta;
	if (result < MFTEMP_ABS_MIN_MC)
		result = MFTEMP_ABS_MIN_MC;
	if (result > MFTEMP_ABS_MAX_MC)
		result = MFTEMP_ABS_MAX_MC;
	return result;
}

#endif /* _MICROFORGE_VIRT_TEMP_CORE_H */
