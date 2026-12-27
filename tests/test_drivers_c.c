/* SPDX-License-Identifier: MIT
 * On-target integration, negative, and concurrency stress test for MicroForge drivers.
 * Compiled into /usr/bin/mf_test_drivers inside Buildroot.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "mftemp_uapi.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/watchdog.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
	if (cond) { g_pass++; printf("[PASS] %s\n", msg); } \
	else { g_fail++; fprintf(stderr, "[FAIL] %s (errno=%d: %s)\n", msg, errno, strerror(errno)); } \
} while (0)

struct race_ctx {
	int fd;
	int iterations;
	volatile int stop;
	int errors;
};

static void *reader_thread(void *arg)
{
	struct race_ctx *ctx = arg;
	for (int i = 0; i < ctx->iterations && !ctx->stop; i++) {
		struct mftemp_sample s;
		if (ioctl(ctx->fd, MFTEMP_IOC_GET_SAMPLE, &s) < 0)
			ctx->errors++;
		else if (s.temp_mc < MFTEMP_ABS_MIN_MC || s.temp_mc > MFTEMP_ABS_MAX_MC)
			ctx->errors++;
	}
	return NULL;
}

static void *writer_thread(void *arg)
{
	struct race_ctx *ctx = arg;
	for (int i = 0; i < ctx->iterations && !ctx->stop; i++) {
		int32_t t = 20000 + (i % 50) * 500;
		if (ioctl(ctx->fd, MFTEMP_IOC_INJECT_TEMP, &t) < 0)
			ctx->errors++;
	}
	return NULL;
}

static int find_gpiochip_label(const char *label, char *out, size_t sz)
{
	DIR *d = opendir("/dev");
	struct dirent *ent;
	if (!d) return -1;
	while ((ent = readdir(d)) != NULL) {
		if (strncmp(ent->d_name, "gpiochip", 8) != 0) continue;
		char p[280];
		snprintf(p, sizeof(p), "/dev/%s", ent->d_name);
		int fd = open(p, O_RDONLY | O_CLOEXEC);
		if (fd < 0) continue;
		struct gpiochip_info info = {0};
		if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) == 0 && strcmp(info.label, label) == 0) {
			int w = snprintf(out, sz, "%s", p);
			close(fd);
			closedir(d);
			return (w > 0 && (size_t)w < sz) ? 0 : -1;
		}
		close(fd);
	}
	closedir(d);
	return -1;
}

static int find_drv_sysfs(const char *drv, char *out, size_t sz)
{
	char dpath[256];
	snprintf(dpath, sizeof(dpath), "/sys/bus/platform/drivers/%s", drv);
	DIR *d = opendir(dpath);
	struct dirent *ent;
	if (!d) return -1;
	while ((ent = readdir(d)) != NULL) {
		if (ent->d_name[0] == '.' || !strcmp(ent->d_name, "bind") ||
		    !strcmp(ent->d_name, "unbind") || !strcmp(ent->d_name, "uevent") ||
		    !strcmp(ent->d_name, "module"))
			continue;
		int w = snprintf(out, sz, "%s/%s", dpath, ent->d_name);
		closedir(d);
		return (w > 0 && (size_t)w < sz) ? 0 : -1;
	}
	closedir(d);
	return -1;
}

static void test_virt_temp(void)
{
	int fd = open("/dev/mftemp0", O_RDWR | O_CLOEXEC);
	CHECK(fd >= 0, "temp: open /dev/mftemp0");
	if (fd < 0) return;

	struct mftemp_config orig = {0};
	CHECK(ioctl(fd, MFTEMP_IOC_GET_CONFIG, &orig) == 0, "temp: GET_CONFIG");
	CHECK(orig.api_version == MFTEMP_API_VERSION, "temp: api_version matches");

	char rbuf[128] = {0};
	ssize_t n = read(fd, rbuf, sizeof(rbuf) - 1);
	CHECK(n > 0 && strstr(rbuf, "temp_mc=") != NULL, "temp: read ASCII sample");

	errno = 0;
	CHECK(ioctl(fd, _IO('Z', 0x7f)) < 0 && errno == ENOTTY, "temp: unknown magic -> ENOTTY");
	errno = 0;
	CHECK(ioctl(fd, MFTEMP_IOC_GET_SAMPLE, (void *)0xdeadbeefUL) < 0 && errno == EFAULT,
	      "temp: bad user pointer -> EFAULT");

	struct mftemp_config bad = orig;
	bad.sampling_interval_ms = 5;
	errno = 0;
	CHECK(ioctl(fd, MFTEMP_IOC_SET_CONFIG, &bad) < 0 && errno == EINVAL,
	      "temp: interval < 100ms -> EINVAL");

	int32_t bad_t = 200000;
	errno = 0;
	CHECK(ioctl(fd, MFTEMP_IOC_INJECT_TEMP, &bad_t) < 0 && errno == ERANGE,
	      "temp: inject out of range -> ERANGE");

	const char *bad_w = "bogus=123\n";
	errno = 0;
	CHECK(write(fd, bad_w, strlen(bad_w)) < 0 && errno == EINVAL,
	      "temp: invalid write command -> EINVAL");

	int32_t hot = 90000;
	CHECK(ioctl(fd, MFTEMP_IOC_INJECT_TEMP, &hot) == 0, "temp: inject 90000 mC");
	struct mftemp_sample s = {0};
	CHECK(ioctl(fd, MFTEMP_IOC_GET_SAMPLE, &s) == 0 && s.temp_mc == 90000 &&
	      (s.alarm_flags & MFTEMP_ALARM_CRIT), "temp: alarm CRIT flag set at 90000 mC");

	struct race_ctx ctx = { .fd = fd, .iterations = 500, .stop = 0, .errors = 0 };
	pthread_t th[6];
	for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, reader_thread, &ctx);
	for (int i = 4; i < 6; i++) pthread_create(&th[i], NULL, writer_thread, &ctx);
	for (int i = 0; i < 6; i++) pthread_join(th[i], NULL);
	CHECK(ctx.errors == 0, "temp: 6-thread concurrency stress (3000 ioctls, 0 errors)");

	const char *clr = "inject=clear\n";
	CHECK(write(fd, clr, strlen(clr)) == (ssize_t)strlen(clr), "temp: clear injected temp");
	close(fd);
}

static void test_virt_gpio(void)
{
	char chip[300] = {0}, sysdir[520] = {0}, stimpath[560] = {0};
	CHECK(find_gpiochip_label("microforge-virt-gpio", chip, sizeof(chip)) == 0,
	      "gpio: locate gpiochip by label");
	if (!chip[0]) return;

	int fd = open(chip, O_RDONLY | O_CLOEXEC);
	CHECK(fd >= 0, "gpio: open gpiochip");
	if (fd < 0) return;

	struct gpio_v2_line_request out_req = {0};
	out_req.offsets[0] = 4;
	out_req.num_lines = 1;
	out_req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
	strncpy(out_req.consumer, "mf_test_out", sizeof(out_req.consumer) - 1);
	int out_ret = ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &out_req);
	CHECK(out_ret == 0, "gpio: request output line 4");
	if (out_ret == 0 && out_req.fd >= 0) {
		struct gpio_v2_line_values lv = { .bits = 1ULL, .mask = 1ULL };
		CHECK(ioctl(out_req.fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &lv) == 0, "gpio: drive line 4 high");
		lv.bits = 0;
		CHECK(ioctl(out_req.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &lv) == 0 && (lv.bits & 1ULL),
		      "gpio: readback line 4 == 1");
		close(out_req.fd);
	}

	struct gpio_v2_line_request in_req = {0};
	in_req.offsets[0] = 3;
	in_req.num_lines = 1;
	in_req.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING;
	in_req.event_buffer_size = 8;
	strncpy(in_req.consumer, "mf_test_in", sizeof(in_req.consumer) - 1);
	int in_ret = ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &in_req);
	CHECK(in_ret == 0, "gpio: request input line 3 rising edge");

	if (in_ret == 0 && in_req.fd >= 0 && find_drv_sysfs("microforge_virt_gpio", sysdir, sizeof(sysdir)) == 0) {
		snprintf(stimpath, sizeof(stimpath), "%s/pin_stimulus", sysdir);
		int sfd = open(stimpath, O_WRONLY | O_CLOEXEC);
		if (sfd >= 0) {
			CHECK(write(sfd, "3=0\n", 4) == 4 && write(sfd, "3=1\n", 4) == 4,
			      "gpio: write pin_stimulus 3=0 then 3=1");
			close(sfd);
		}
		struct pollfd pfd = { .fd = in_req.fd, .events = POLLIN };
		int pr = poll(&pfd, 1, 1000);
		struct gpio_v2_line_event ev = {0};
		ssize_t rn = (pr > 0) ? read(in_req.fd, &ev, sizeof(ev)) : -1;
		CHECK(pr > 0 && rn == (ssize_t)sizeof(ev) && ev.id == GPIO_V2_LINE_EVENT_RISING_EDGE,
		      "gpio: rising edge event received via irq_sim");
		close(in_req.fd);
	}

	struct gpio_v2_line_request bad_req = {0};
	bad_req.offsets[0] = 99;
	bad_req.num_lines = 1;
	bad_req.config.flags = GPIO_V2_LINE_FLAG_INPUT;
	errno = 0;
	CHECK(ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &bad_req) < 0 && errno == EINVAL,
	      "gpio: invalid offset 99 -> EINVAL");
	close(fd);
}

static void test_virt_wdt(void)
{
	char sysdir[520] = {0}, ppath[560] = {0}, pol[32] = {0};
	if (find_drv_sysfs("microforge_virt_wdt", sysdir, sizeof(sysdir)) == 0) {
		snprintf(ppath, sizeof(ppath), "%s/policy", sysdir);
		int pfd = open(ppath, O_RDONLY | O_CLOEXEC);
		if (pfd >= 0) {
			ssize_t r = read(pfd, pol, sizeof(pol) - 1);
			if (r > 0) pol[r] = '\0';
			close(pfd);
		}
	}
	int fd = open("/dev/watchdog0", O_RDWR | O_CLOEXEC);
	CHECK(fd >= 0, "wdt: open /dev/watchdog0");
	if (fd < 0) return;

	struct watchdog_info info = {0};
	CHECK(ioctl(fd, WDIOC_GETSUPPORT, &info) == 0 &&
	      strstr((char *)info.identity, "MicroForge") != NULL, "wdt: GETSUPPORT identity");

	int timeout = 2;
	CHECK(ioctl(fd, WDIOC_SETTIMEOUT, &timeout) == 0, "wdt: set timeout=2s");
	CHECK(ioctl(fd, WDIOC_KEEPALIVE, 0) == 0, "wdt: keepalive ping");

	int bad_to = 9999;
	errno = 0;
	CHECK(ioctl(fd, WDIOC_SETTIMEOUT, &bad_to) < 0 && errno == EINVAL,
	      "wdt: timeout=9999s -> EINVAL");

	if (sysdir[0] && strstr(pol, "event-only") != NULL) {
		char epath[560], ebuf[32] = {0};
		long before = 0, after = 0;
		snprintf(epath, sizeof(epath), "%s/expired_count", sysdir);
		int efd = open(epath, O_RDONLY | O_CLOEXEC);
		if (efd >= 0) { if (read(efd, ebuf, sizeof(ebuf) - 1) > 0) before = atol(ebuf); close(efd); }

		sleep(4);
		memset(ebuf, 0, sizeof(ebuf));
		efd = open(epath, O_RDONLY | O_CLOEXEC);
		if (efd >= 0) { if (read(efd, ebuf, sizeof(ebuf) - 1) > 0) after = atol(ebuf); close(efd); }
		CHECK(after > before, "wdt: event-only timeout incremented expired_count");
	}

	CHECK(write(fd, "V", 1) == 1, "wdt: magic close 'V'");
	close(fd);
}

int main(void)
{
	printf("=== MicroForge On-Target Driver Validation ===\n");
	test_virt_temp();
	test_virt_gpio();
	test_virt_wdt();
	printf("=== Result: %d passed, %d failed ===\n", g_pass, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
