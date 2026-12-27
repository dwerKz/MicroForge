/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"
#include "mftemp_uapi.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <linux/gpio.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static void on_term(int sig) { (void)sig; g_stop = 1; }

static int open_gpio_events(void)
{
	char chip[128];
	uint32_t lines = 0;

	if (mf_gpiochip_find_by_label(MF_GPIO_LABEL_DEFAULT, chip, sizeof(chip), &lines) < 0)
		return -1;
	if (lines == 0)
		return -1;

	int fd = open(chip, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;

	struct gpio_v2_line_request req;
	memset(&req, 0, sizeof(req));
	uint32_t mon = (lines < 3) ? lines : 3;
	for (uint32_t i = 0; i < mon; i++)
		req.offsets[i] = i;
	req.num_lines = mon;
	req.config.flags = GPIO_V2_LINE_FLAG_INPUT |
			   GPIO_V2_LINE_FLAG_EDGE_RISING |
			   GPIO_V2_LINE_FLAG_EDGE_FALLING;
	req.event_buffer_size = 16;
	strncpy(req.consumer, "mfhwmond", sizeof(req.consumer) - 1);

	int ret = ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &req);
	close(fd);
	if (ret < 0)
		return -1;
	return req.fd;
}

int main(int argc, char **argv)
{
	int interval_ms = 1000;
	int warn_mc = 65000, crit_mc = 85000;
	const char *pid_file = "/run/microforge/mfhwmond.pid";

	static const struct option opts[] = {
		{ "interval-ms", required_argument, NULL, 'i' },
		{ "warn-mc",     required_argument, NULL, 'w' },
		{ "crit-mc",     required_argument, NULL, 'c' },
		{ "pid-file",    required_argument, NULL, 'p' },
		{ "help",        no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int opt;
	while ((opt = getopt_long(argc, argv, "i:w:c:p:h", opts, NULL)) != -1) {
		switch (opt) {
		case 'i': interval_ms = atoi(optarg); break;
		case 'w': warn_mc = atoi(optarg); break;
		case 'c': crit_mc = atoi(optarg); break;
		case 'p': pid_file = optarg; break;
		case 'h':
			printf("Usage: %s [--interval-ms N] [--warn-mc N] [--crit-mc N] [--pid-file P]\n", argv[0]);
			return 0;
		default: return 2;
		}
	}

	signal(SIGTERM, on_term);
	signal(SIGINT, on_term);
	mkdir("/run/microforge", 0755);
	mf_pidfile_write(pid_file);
	mf_log_send("mfhwmond", "INFO", "SERVICE_STARTED", "monitoring virt_temp and virt_gpio");

	int temp_fd = open(MF_TEMP_DEV_DEFAULT, O_RDONLY | O_CLOEXEC);
	int gpio_fd = open_gpio_events();
	int last_state = 0; /* 0=normal, 1=warn, 2=crit */

	while (!g_stop) {
		mf_heartbeat_touch("mfhwmond");

		if (temp_fd < 0)
			temp_fd = open(MF_TEMP_DEV_DEFAULT, O_RDONLY | O_CLOEXEC);
		if (gpio_fd < 0)
			gpio_fd = open_gpio_events();

		if (temp_fd >= 0) {
			struct mftemp_sample s;
			if (ioctl(temp_fd, MFTEMP_IOC_GET_SAMPLE, &s) == 0) {
				int cur_state = (s.temp_mc >= crit_mc) ? 2 :
						(s.temp_mc >= warn_mc) ? 1 : 0;
				/* Hysteresis prevents flapping right on the boundary */
				if (cur_state != last_state) {
					if (cur_state < last_state &&
					    ((last_state == 2 && s.temp_mc > crit_mc - 2000) ||
					     (last_state == 1 && s.temp_mc > warn_mc - 2000))) {
						/* stay latched */
					} else {
						char det[128];
						snprintf(det, sizeof(det), "temp_mc=%d seq=%llu",
							 s.temp_mc, (unsigned long long)s.seq);
						if (cur_state == 2)
							mf_log_send("mfhwmond", "CRIT", "TEMP_CRITICAL", det);
						else if (cur_state == 1)
							mf_log_send("mfhwmond", "WARN", "TEMP_HIGH", det);
						else
							mf_log_send("mfhwmond", "INFO", "TEMP_NORMAL", det);
						last_state = cur_state;
					}
				}
			}
		}

		if (gpio_fd >= 0) {
			struct pollfd pfd = { .fd = gpio_fd, .events = POLLIN };
			int poll_ms = (interval_ms > 0) ? interval_ms : 1000;
			if (poll(&pfd, 1, poll_ms) > 0 && (pfd.revents & POLLIN)) {
				struct gpio_v2_line_event ev;
				while (read(gpio_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
					char det[128];
					snprintf(det, sizeof(det), "line=%u edge=%s seq=%u",
						 ev.offset,
						 ev.id == GPIO_V2_LINE_EVENT_RISING_EDGE ? "rising" : "falling",
						 ev.seqno);
					mf_log_send("mfhwmond", "INFO", "GPIO_EDGE", det);
					if (g_stop) break;
					pfd.revents = 0;
					if (poll(&pfd, 1, 0) <= 0) break;
				}
			}
		} else {
			int sleep_ms = (interval_ms > 0) ? interval_ms : 1000;
			struct timespec ts = { sleep_ms / 1000, (long)(sleep_ms % 1000) * 1000000L };
			nanosleep(&ts, NULL);
		}
	}

	if (temp_fd >= 0) close(temp_fd);
	if (gpio_fd >= 0) close(gpio_fd);
	unlink(pid_file);
	return 0;
}
