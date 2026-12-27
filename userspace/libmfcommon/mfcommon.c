/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static void rtrim(char *s)
{
	size_t n = strlen(s);

	while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
			 s[n - 1] == ' ' || s[n - 1] == '\t')) {
		s[--n] = '\0';
	}
}

int mf_read_file_str(const char *path, char *buf, size_t sz)
{
	int fd;
	ssize_t n;
	size_t total = 0;

	if (!path || !buf || sz < 2)
		return -EINVAL;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;

	while (total < sz - 1) {
		n = read(fd, buf + total, sz - 1 - total);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			int err = -errno;
			close(fd);
			return err;
		}
		if (n == 0)
			break;
		total += (size_t)n;
	}
	close(fd);
	buf[total] = '\0';
	rtrim(buf);
	return (int)total;
}

int mf_read_file_i64(const char *path, int64_t *out)
{
	char buf[64];
	char *end = NULL;
	long long val;
	int ret;

	if (!out)
		return -EINVAL;
	ret = mf_read_file_str(path, buf, sizeof(buf));
	if (ret < 0)
		return ret;
	errno = 0;
	val = strtoll(buf, &end, 10);
	if (errno != 0 || end == buf || *end != '\0')
		return -EINVAL;
	*out = (int64_t)val;
	return 0;
}

int mf_write_file_str(const char *path, const char *data)
{
	int fd;
	size_t len, off = 0;
	ssize_t n;

	if (!path || !data)
		return -EINVAL;
	fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	len = strlen(data);
	while (off < len) {
		n = write(fd, data + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			int err = -errno;
			close(fd);
			return err;
		}
		off += (size_t)n;
	}
	if (close(fd) < 0)
		return -errno;
	return 0;
}

int mf_write_file_atomic(const char *path, const char *data)
{
	char tmp[512];
	int fd, len;
	size_t total, off = 0;
	ssize_t n;

	if (!path || !data)
		return -EINVAL;
	len = snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
	if (len < 0 || (size_t)len >= sizeof(tmp))
		return -ENAMETOOLONG;

	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return -errno;

	total = strlen(data);
	while (off < total) {
		n = write(fd, data + off, total - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			int err = -errno;
			close(fd);
			unlink(tmp);
			return err;
		}
		off += (size_t)n;
	}
	if (close(fd) < 0) {
		int err = -errno;
		unlink(tmp);
		return err;
	}
	if (rename(tmp, path) < 0) {
		int err = -errno;
		unlink(tmp);
		return err;
	}
	return 0;
}

int mf_json_escape(const char *src, char *dst, size_t dst_sz)
{
	size_t j = 0;

	if (!dst || dst_sz == 0)
		return -EINVAL;
	if (!src) {
		dst[0] = '\0';
		return 0;
	}

	for (size_t i = 0; src[i] != '\0'; i++) {
		unsigned char c = (unsigned char)src[i];
		const char *esc = NULL;
		char ubuf[8];

		switch (c) {
		case '"':  esc = "\\\""; break;
		case '\\': esc = "\\\\"; break;
		case '\b': esc = "\\b";  break;
		case '\f': esc = "\\f";  break;
		case '\n': esc = "\\n";  break;
		case '\r': esc = "\\r";  break;
		case '\t': esc = "\\t";  break;
		default:
			if (c < 0x20) {
				snprintf(ubuf, sizeof(ubuf), "\\u%04x", c);
				esc = ubuf;
			}
			break;
		}
		if (esc) {
			size_t elen = strlen(esc);
			if (j + elen + 1 > dst_sz) {
				dst[j] = '\0';
				return -ENOSPC;
			}
			memcpy(dst + j, esc, elen);
			j += elen;
		} else {
			if (j + 2 > dst_sz) {
				dst[j] = '\0';
				return -ENOSPC;
			}
			dst[j++] = (char)c;
		}
	}
	dst[j] = '\0';
	return (int)j;
}

int mf_hwmon_find_by_name(const char *target_name, char *out_dir, size_t out_sz)
{
	DIR *d;
	struct dirent *ent;

	if (!target_name || !out_dir || out_sz == 0)
		return -EINVAL;
	d = opendir("/sys/class/hwmon");
	if (!d)
		return -errno;

	while ((ent = readdir(d)) != NULL) {
		char npath[320], name[64];

		if (strncmp(ent->d_name, "hwmon", 5) != 0)
			continue;
		snprintf(npath, sizeof(npath), "/sys/class/hwmon/%s/name", ent->d_name);
		if (mf_read_file_str(npath, name, sizeof(name)) < 0)
			continue;
		if (strcmp(name, target_name) == 0) {
			int w = snprintf(out_dir, out_sz, "/sys/class/hwmon/%s", ent->d_name);
			closedir(d);
			return (w > 0 && (size_t)w < out_sz) ? 0 : -ENAMETOOLONG;
		}
	}
	closedir(d);
	return -ENOENT;
}

int mf_platform_drv_find_dev(const char *drv_name, char *out_dir, size_t out_sz)
{
	char dpath[256];
	DIR *d;
	struct dirent *ent;

	if (!drv_name || !out_dir || out_sz == 0)
		return -EINVAL;
	snprintf(dpath, sizeof(dpath), "/sys/bus/platform/drivers/%s", drv_name);
	d = opendir(dpath);
	if (!d)
		return -errno;

	while ((ent = readdir(d)) != NULL) {
		if (ent->d_name[0] == '.')
			continue;
		if (strcmp(ent->d_name, "bind") == 0 ||
		    strcmp(ent->d_name, "unbind") == 0 ||
		    strcmp(ent->d_name, "uevent") == 0 ||
		    strcmp(ent->d_name, "module") == 0)
			continue;
		int w = snprintf(out_dir, out_sz, "%s/%s", dpath, ent->d_name);
		closedir(d);
		return (w > 0 && (size_t)w < out_sz) ? 0 : -ENAMETOOLONG;
	}
	closedir(d);
	return -ENOENT;
}

int mf_gpiochip_find_by_label(const char *label, char *out_dev, size_t out_sz, uint32_t *out_lines)
{
	DIR *d;
	struct dirent *ent;

	if (!label || !out_dev || out_sz == 0)
		return -EINVAL;
	d = opendir("/dev");
	if (!d)
		return -errno;

	while ((ent = readdir(d)) != NULL) {
		char devpath[300];
		struct gpiochip_info info;
		int fd;

		if (strncmp(ent->d_name, "gpiochip", 8) != 0)
			continue;
		snprintf(devpath, sizeof(devpath), "/dev/%s", ent->d_name);
		fd = open(devpath, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		memset(&info, 0, sizeof(info));
		if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) == 0 &&
		    strcmp(info.label, label) == 0) {
			close(fd);
			closedir(d);
			if (out_lines)
				*out_lines = info.lines;
			int w = snprintf(out_dev, out_sz, "%s", devpath);
			return (w >= 0 && (size_t)w < out_sz) ? 0 : -ENAMETOOLONG;
		}
		close(fd);
	}
	closedir(d);
	return -ENOENT;
}

int64_t mf_monotonic_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
		return 0;
	return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

void mf_iso_utc_now(char *buf, size_t sz)
{
	struct timespec ts;
	struct tm tm_utc;

	if (!buf || sz < 25)
		return;
	clock_gettime(CLOCK_REALTIME, &ts);
	gmtime_r(&ts.tv_sec, &tm_utc);
	snprintf(buf, sz, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
		 tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
		 tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec,
		 ts.tv_nsec / 1000000L);
}

int mf_log_send(const char *service, const char *severity,
		const char *event, const char *detail)
{
	int fd, len;
	struct sockaddr_un addr;
	char payload[MF_MAX_LOG_DGRAM];

	fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0)
		return -errno;

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, MF_LOG_SOCK_PATH, sizeof(addr.sun_path) - 1);

	len = snprintf(payload, sizeof(payload), "%s|%s|%s|%s",
		       severity ? severity : "INFO",
		       service ? service : "unknown",
		       event ? event : "EVENT",
		       detail ? detail : "");
	if (len < 0) {
		close(fd);
		return -EINVAL;
	}
	if (len >= (int)sizeof(payload))
		len = (int)sizeof(payload) - 1;

	if (sendto(fd, payload, (size_t)len, MSG_DONTWAIT,
		   (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		int err = -errno;
		close(fd);
		return err;
	}
	close(fd);
	return 0;
}

int mf_heartbeat_touch(const char *service)
{
	char path[256], data[64];

	if (!service || !service[0])
		return -EINVAL;

	mkdir("/run/microforge", 0755);
	mkdir(MF_HB_DIR, 0755);
	snprintf(path, sizeof(path), "%s/%s.hb", MF_HB_DIR, service);
	snprintf(data, sizeof(data), "%lld %ld\n",
		 (long long)mf_monotonic_ms(), (long)getpid());
	return mf_write_file_atomic(path, data);
}

int mf_heartbeat_read(const char *service, int64_t *out_mono_ms, pid_t *out_pid)
{
	char path[256], buf[64];
	long long ms = 0;
	long pid = 0;

	if (!service || !service[0])
		return -EINVAL;

	snprintf(path, sizeof(path), "%s/%s.hb", MF_HB_DIR, service);
	if (mf_read_file_str(path, buf, sizeof(buf)) < 0)
		return -ENOENT;
	if (sscanf(buf, "%lld %ld", &ms, &pid) != 2)
		return -EINVAL;
	if (out_mono_ms)
		*out_mono_ms = (int64_t)ms;
	if (out_pid)
		*out_pid = (pid_t)pid;
	return 0;
}

bool mf_pid_alive(pid_t pid)
{
	if (pid <= 0)
		return false;
	return (kill(pid, 0) == 0 || errno == EPERM);
}

int mf_pidfile_read(const char *path, pid_t *out_pid)
{
	int64_t val = 0;

	if (mf_read_file_i64(path, &val) < 0 || val <= 0)
		return -ENOENT;
	*out_pid = (pid_t)val;
	return 0;
}

int mf_pidfile_write(const char *path)
{
	char buf[32];

	snprintf(buf, sizeof(buf), "%ld\n", (long)getpid());
	return mf_write_file_atomic(path, buf);
}
