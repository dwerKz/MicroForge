/* SPDX-License-Identifier: MIT */
#ifndef MICROFORGE_COMMON_H
#define MICROFORGE_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <sys/types.h>

#define MF_LOG_SOCK_PATH	"/run/microforge/log.sock"
#define MF_LOG_FILE_DEFAULT	"/var/log/microforge/events.ndjson"
#define MF_HB_DIR		"/run/microforge/hb"
#define MF_TEMP_DEV_DEFAULT	"/dev/mftemp0"
#define MF_GPIO_LABEL_DEFAULT	"microforge-virt-gpio"
#define MF_WDT_DEV_DEFAULT	"/dev/watchdog0"
#define MF_HEALTH_JSON_PATH	"/run/microforge/health.json"

#define MF_MAX_LOG_DGRAM	1024

int mf_read_file_str(const char *path, char *buf, size_t sz);
int mf_read_file_i64(const char *path, int64_t *out);
int mf_write_file_str(const char *path, const char *data);
int mf_write_file_atomic(const char *path, const char *data);

int mf_json_escape(const char *src, char *dst, size_t dst_sz);
int mf_hwmon_find_by_name(const char *target_name, char *out_dir, size_t out_sz);
int mf_platform_drv_find_dev(const char *drv_name, char *out_dir, size_t out_sz);
int mf_gpiochip_find_by_label(const char *label, char *out_dev, size_t out_sz, uint32_t *out_lines);

int64_t mf_monotonic_ms(void);
void mf_iso_utc_now(char *buf, size_t sz);

int mf_log_send(const char *service, const char *severity,
		const char *event, const char *detail);

int mf_heartbeat_touch(const char *service);
int mf_heartbeat_read(const char *service, int64_t *out_mono_ms, pid_t *out_pid);
bool mf_pid_alive(pid_t pid);
int mf_pidfile_read(const char *path, pid_t *out_pid);
int mf_pidfile_write(const char *path);

#endif /* MICROFORGE_COMMON_H */
