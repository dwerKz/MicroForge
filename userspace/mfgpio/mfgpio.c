/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <linux/gpio.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void print_usage(const char *prog)
{
	fprintf(stderr,
		"Usage: %s [options]\n"
		"  --chip <dev>           Path to /dev/gpiochipN (auto-discovers %s)\n"
		"  --info                 Show chip and per-line metadata\n"
		"  --get <line>           Read logic state of a line\n"
		"  --set <line>=<0|1>     Request line as output and drive value\n"
		"  --stim <line>=<0|1>    Drive external input stimulus via sysfs\n"
		"  --watch <line>         Wait for edge event on input line\n"
		"  --edge <r|f|b>         Edge filter: rising|falling|both (default both)\n"
		"  --timeout <ms>         Watch timeout in ms (default 5000)\n"
		"  --json                 Structured JSON output\n"
		"  --help                 Show this help\n",
		prog, MF_GPIO_LABEL_DEFAULT);
}

static int parse_pair(const char *arg, uint32_t *line, uint32_t *val)
{
	unsigned int l = 0, v = 0;
	char extra = 0;

	if (sscanf(arg, "%u=%u%c", &l, &v, &extra) != 2 || v > 1)
		return -1;
	*line = l;
	*val = v;
	return 0;
}

int main(int argc, char **argv)
{
	char chip_buf[128] = {0};
	const char *chip = NULL;
	bool as_json = false, do_info = false, do_get = false, do_set = false, do_stim = false, do_watch = false;
	uint32_t line = 0, val = 0, num_lines = 0;
	int timeout_ms = 5000;
	const char *edge_str = "both";

	static const struct option opts[] = {
		{ "chip",    required_argument, NULL, 'c' },
		{ "info",    no_argument,       NULL, 'i' },
		{ "get",     required_argument, NULL, 'g' },
		{ "set",     required_argument, NULL, 's' },
		{ "stim",    required_argument, NULL, 'S' },
		{ "watch",   required_argument, NULL, 'w' },
		{ "edge",    required_argument, NULL, 'e' },
		{ "timeout", required_argument, NULL, 't' },
		{ "json",    no_argument,       NULL, 'j' },
		{ "help",    no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};

	int opt;
	while ((opt = getopt_long(argc, argv, "c:ig:s:S:w:e:t:jh", opts, NULL)) != -1) {
		switch (opt) {
		case 'c': chip = optarg; break;
		case 'i': do_info = true; break;
		case 'g': line = (uint32_t)strtoul(optarg, NULL, 10); do_get = true; break;
		case 's':
			if (parse_pair(optarg, &line, &val) < 0) {
				fprintf(stderr, "error: --set expects <line>=<0|1>\n");
				return 2;
			}
			do_set = true;
			break;
		case 'S':
			if (parse_pair(optarg, &line, &val) < 0) {
				fprintf(stderr, "error: --stim expects <line>=<0|1>\n");
				return 2;
			}
			do_stim = true;
			break;
		case 'w': line = (uint32_t)strtoul(optarg, NULL, 10); do_watch = true; break;
		case 'e': edge_str = optarg; break;
		case 't': timeout_ms = atoi(optarg); break;
		case 'j': as_json = true; break;
		case 'h': print_usage(argv[0]); return 0;
		default: print_usage(argv[0]); return 2;
		}
	}

	if (do_stim) {
		char devdir[256], spath[320], payload[32];
		if (mf_platform_drv_find_dev("microforge_virt_gpio", devdir, sizeof(devdir)) < 0) {
			fprintf(stderr, "error: virt_gpio platform device not found\n");
			return 1;
		}
		snprintf(spath, sizeof(spath), "%s/pin_stimulus", devdir);
		snprintf(payload, sizeof(payload), "%u=%u\n", line, val);
		int ret = mf_write_file_str(spath, payload);
		if (ret < 0) {
			fprintf(stderr, "error: pin_stimulus(%s): %s\n", payload, strerror(-ret));
			return 1;
		}
		if (as_json)
			printf("{\"stimulus\":true,\"line\":%u,\"value\":%u}\n", line, val);
		else
			printf("stimulus line=%u value=%u\n", line, val);
		return 0;
	}

	if (!chip) {
		if (mf_gpiochip_find_by_label(MF_GPIO_LABEL_DEFAULT, chip_buf,
					      sizeof(chip_buf), &num_lines) < 0) {
			fprintf(stderr, "error: gpiochip '%s' not found\n", MF_GPIO_LABEL_DEFAULT);
			return 1;
		}
		chip = chip_buf;
	}

	int fd = open(chip, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "error: open(%s): %s\n", chip, strerror(errno));
		return 1;
	}

	struct gpiochip_info info;
	memset(&info, 0, sizeof(info));
	if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) < 0) {
		fprintf(stderr, "error: GPIO_GET_CHIPINFO_IOCTL: %s\n", strerror(errno));
		close(fd);
		return 1;
	}

	if (do_info || (!do_get && !do_set && !do_watch)) {
		char e_chip[512] = {0}, e_name[256] = {0}, e_label[256] = {0};
		bool first = true;
		if (as_json) {
			mf_json_escape(chip, e_chip, sizeof(e_chip));
			mf_json_escape(info.name, e_name, sizeof(e_name));
			mf_json_escape(info.label, e_label, sizeof(e_label));
			printf("{\"device\":\"%s\",\"name\":\"%s\",\"label\":\"%s\",\"lines\":[",
			       e_chip, e_name, e_label);
		} else {
			printf("device=%s name=%s label=%s lines=%u\n",
			       chip, info.name, info.label, info.lines);
		}
		for (uint32_t i = 0; i < info.lines; i++) {
			struct gpio_v2_line_info li;
			memset(&li, 0, sizeof(li));
			li.offset = i;
			if (ioctl(fd, GPIO_V2_GET_LINEINFO_IOCTL, &li) < 0)
				continue;
			const char *dir = (li.flags & GPIO_V2_LINE_FLAG_OUTPUT) ? "out" : "in";
			if (as_json) {
				char e_cons[256] = {0};
				mf_json_escape(li.consumer, e_cons, sizeof(e_cons));
				printf("%s{\"offset\":%u,\"dir\":\"%s\",\"used\":%s,\"consumer\":\"%s\"}",
				       first ? "" : ",", li.offset, dir,
				       (li.flags & GPIO_V2_LINE_FLAG_USED) ? "true" : "false",
				       e_cons);
				first = false;
			} else {
				printf("  line[%u]: dir=%s used=%d consumer='%s'\n",
				       li.offset, dir, !!(li.flags & GPIO_V2_LINE_FLAG_USED),
				       li.consumer);
			}
		}
		if (as_json)
			printf("]}\n");
		close(fd);
		return 0;
	}

	if (line >= info.lines) {
		fprintf(stderr, "error: line %u out of range (0..%u)\n", line, info.lines - 1);
		close(fd);
		return 2;
	}

	struct gpio_v2_line_request req;
	memset(&req, 0, sizeof(req));
	req.offsets[0] = line;
	req.num_lines = 1;
	strncpy(req.consumer, "mfgpio", sizeof(req.consumer) - 1);

	if (do_set) {
		req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
		req.config.num_attrs = 1;
		req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
		req.config.attrs[0].attr.values = val ? 1ULL : 0ULL;
		req.config.attrs[0].mask = 1ULL;
	} else if (do_watch) {
		uint64_t eflags = GPIO_V2_LINE_FLAG_INPUT;
		if (strcmp(edge_str, "rising") == 0 || strcmp(edge_str, "r") == 0)
			eflags |= GPIO_V2_LINE_FLAG_EDGE_RISING;
		else if (strcmp(edge_str, "falling") == 0 || strcmp(edge_str, "f") == 0)
			eflags |= GPIO_V2_LINE_FLAG_EDGE_FALLING;
		else if (strcmp(edge_str, "both") == 0 || strcmp(edge_str, "b") == 0)
			eflags |= GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING;
		else {
			fprintf(stderr, "error: invalid --edge '%s' (rising|falling|both)\n", edge_str);
			close(fd);
			return 2;
		}
		req.config.flags = eflags;
		req.event_buffer_size = 16;
	} else {
		req.config.flags = GPIO_V2_LINE_FLAG_INPUT;
	}

	if (ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
		fprintf(stderr, "error: GPIO_V2_GET_LINE_IOCTL: %s\n", strerror(errno));
		close(fd);
		return 1;
	}
	close(fd);

	if (do_get) {
		struct gpio_v2_line_values lv = { .bits = 0, .mask = 1ULL };
		if (ioctl(req.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &lv) < 0) {
			fprintf(stderr, "error: GET_VALUES: %s\n", strerror(errno));
			close(req.fd);
			return 1;
		}
		int v = (lv.bits & 1ULL) ? 1 : 0;
		if (as_json) {
			char e_chip[512] = {0};
			mf_json_escape(chip, e_chip, sizeof(e_chip));
			printf("{\"chip\":\"%s\",\"line\":%u,\"value\":%d}\n", e_chip, line, v);
		}
		else
			printf("%d\n", v);
	} else if (do_set) {
		struct gpio_v2_line_values lv = { .bits = val ? 1ULL : 0ULL, .mask = 1ULL };
		if (ioctl(req.fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &lv) < 0) {
			fprintf(stderr, "error: SET_VALUES: %s\n", strerror(errno));
			close(req.fd);
			return 1;
		}
		if (as_json) {
			char e_chip[512] = {0};
			mf_json_escape(chip, e_chip, sizeof(e_chip));
			printf("{\"chip\":\"%s\",\"line\":%u,\"value\":%u}\n", e_chip, line, val);
		}
		else
			printf("set line=%u value=%u\n", line, val);
	} else if (do_watch) {
		struct pollfd pfd = { .fd = req.fd, .events = POLLIN };
		int pr = poll(&pfd, 1, timeout_ms);
		if (pr < 0) {
			fprintf(stderr, "error: poll: %s\n", strerror(errno));
			close(req.fd);
			return 1;
		}
		if (pr == 0) {
			fprintf(stderr, "timeout waiting for edge event on line %u\n", line);
			close(req.fd);
			return 3;
		}
		struct gpio_v2_line_event ev;
		if (read(req.fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev)) {
			fprintf(stderr, "error: read event: %s\n", strerror(errno));
			close(req.fd);
			return 1;
		}
		const char *ename = (ev.id == GPIO_V2_LINE_EVENT_RISING_EDGE) ? "rising" : "falling";
		if (as_json) {
			printf("{\"line\":%u,\"edge\":\"%s\",\"timestamp_ns\":%llu,\"seqno\":%u}\n",
			       ev.offset, ename, (unsigned long long)ev.timestamp_ns, ev.seqno);
		} else {
			printf("edge line=%u type=%s ts_ns=%llu seq=%u\n",
			       ev.offset, ename, (unsigned long long)ev.timestamp_ns, ev.seqno);
		}
	}

	close(req.fd);
	return 0;
}
