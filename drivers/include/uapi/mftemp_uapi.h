/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
#ifndef _MICROFORGE_MFTEMP_UAPI_H
#define _MICROFORGE_MFTEMP_UAPI_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define MFTEMP_API_VERSION	1U
#define MFTEMP_IOC_MAGIC	'M'

#define MFTEMP_MODE_STATIC	0U
#define MFTEMP_MODE_SINE	1U
#define MFTEMP_MODE_RAMP	2U

#define MFTEMP_MIN_INTERVAL_MS	100U
#define MFTEMP_MAX_INTERVAL_MS	60000U

#define MFTEMP_ABS_MIN_MC	(-40000)
#define MFTEMP_ABS_MAX_MC	125000

#define MFTEMP_ALARM_NONE	0U
#define MFTEMP_ALARM_LOW	(1U << 0)
#define MFTEMP_ALARM_WARN	(1U << 1)
#define MFTEMP_ALARM_CRIT	(1U << 2)

/* Naturally aligned, zero implicit padding to prevent kernel stack leaks */
struct mftemp_sample {
	__u64 timestamp_ns;
	__u64 seq;
	__s32 temp_mc;
	__u32 alarm_flags;
};

struct mftemp_config {
	__u32 api_version;
	__u32 sampling_interval_ms;
	__u32 mode;
	__s32 min_mc;
	__s32 warn_mc;
	__s32 crit_mc;
};

struct mftemp_stats {
	__u64 total_samples;
	__u64 alarm_events;
	__s32 last_min_mc;
	__s32 last_max_mc;
	__s32 current_temp_mc;
	__u32 active_mode;
};

#define MFTEMP_IOC_GET_SAMPLE	_IOR(MFTEMP_IOC_MAGIC, 0x01, struct mftemp_sample)
#define MFTEMP_IOC_GET_CONFIG	_IOR(MFTEMP_IOC_MAGIC, 0x02, struct mftemp_config)
#define MFTEMP_IOC_SET_CONFIG	_IOW(MFTEMP_IOC_MAGIC, 0x03, struct mftemp_config)
#define MFTEMP_IOC_INJECT_TEMP	_IOW(MFTEMP_IOC_MAGIC, 0x04, __s32)
#define MFTEMP_IOC_GET_STATS	_IOR(MFTEMP_IOC_MAGIC, 0x05, struct mftemp_stats)
#define MFTEMP_IOC_RESET_STATS	_IO(MFTEMP_IOC_MAGIC,  0x06)

#endif /* _MICROFORGE_MFTEMP_UAPI_H */
