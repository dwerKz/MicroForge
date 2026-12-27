/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"
#include "mftemp_uapi.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static const char *mode_name(uint32_t mode)
{
	switch (mode) {
	case MFTEMP_MODE_STATIC: return "static";
	case MFTEMP_MODE_SINE:   return "sine";
	case MFTEMP_MODE_RAMP:   return "ramp";
	default:                 return "unknown";
	}
}

static int parse_mode(const char *s, uint32_t *out)
{
	if (strcmp(s, "static") == 0) { *out = MFTEMP_MODE_STATIC; return 0; }
	if (strcmp(s, "sine") == 0)   { *out = MFTEMP_MODE_SINE; return 0; }
	if (strcmp(s, "ramp") == 0)   { *out = MFTEMP_MODE_RAMP; return 0; }
	return -1;
}

static void print_usage(const char *prog)
{
	fprintf(stderr,
		"Usage: %s [options]\n"
		"  --device <path>          Sensor device (default %s)\n"
		"  --get                    Read current sample (default action)\n"
		"  --stats                  Show driver sample/alarm statistics\n"
		"  --reset-stats            Reset driver statistics\n"
		"  --set-interval <ms>      Configure sampling interval (100..60000)\n"
		"  --set-mode <mode>        Configure waveform (static|sine|ramp)\n"
		"  --inject <mC>            Inject temperature in millidegrees C\n"
		"  --clear-inject           Clear injected override\n"
		"  --thresholds <min:w:c>   Set thresholds in millidegrees C\n"
		"  --watch <count>          Stream N samples\n"
		"  --hwmon-check            Compare /dev/mftemp0 against hwmon sysfs\n"
		"  --json                   Output structured JSON\n"
		"  --help                   Show this help\n",
		prog, MF_TEMP_DEV_DEFAULT);
}

int main(int argc, char **argv)
{
	const char *dev = MF_TEMP_DEV_DEFAULT;
	bool as_json = false, do_stats = false, do_reset = false, do_hwmon = false, do_clear = false;
	bool has_interval = false, has_mode = false, has_inject = false, has_thresh = false;
	uint32_t interval_ms = 0, mode = 0;
	int32_t inject_mc = 0, t_min = 0, t_warn = 0, t_crit = 0;
	int watch_n = 0;

	static const struct option opts[] = {
		{ "device",       required_argument, NULL, 'd' },
		{ "get",          no_argument,       NULL, 'g' },
		{ "stats",        no_argument,       NULL, 's' },
		{ "reset-stats",  no_argument,       NULL, 'R' },
		{ "set-interval", required_argument, NULL, 'i' },
		{ "set-mode",     required_argument, NULL, 'm' },
		{ "inject",       required_argument, NULL, 'I' },
		{ "clear-inject", no_argument,       NULL, 'C' },
		{ "thresholds",   required_argument, NULL, 't' },
		{ "watch",        required_argument, NULL, 'w' },
		{ "hwmon-check",  no_argument,       NULL, 'H' },
		{ "json",         no_argument,       NULL, 'j' },
		{ "help",         no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};

	int opt;
	while ((opt = getopt_long(argc, argv, "d:gsRi:m:I:Ct:w:Hjh", opts, NULL)) != -1) {
		switch (opt) {
		case 'd': dev = optarg; break;
		case 'g': break;
		case 's': do_stats = true; break;
		case 'R': do_reset = true; break;
		case 'i': interval_ms = (uint32_t)strtoul(optarg, NULL, 10); has_interval = true; break;
		case 'm':
			if (parse_mode(optarg, &mode) < 0) {
				fprintf(stderr, "error: invalid mode '%s'\n", optarg);
				return 2;
			}
			has_mode = true;
			break;
		case 'I': inject_mc = (int32_t)strtol(optarg, NULL, 10); has_inject = true; break;
		case 'C': do_clear = true; break;
		case 't':
			if (sscanf(optarg, "%d:%d:%d", &t_min, &t_warn, &t_crit) != 3) {
				fprintf(stderr, "error: thresholds must be min:warn:crit\n");
				return 2;
			}
			has_thresh = true;
			break;
		case 'w': watch_n = atoi(optarg); break;
		case 'H': do_hwmon = true; break;
		case 'j': as_json = true; break;
		case 'h': print_usage(argv[0]); return 0;
		default: print_usage(argv[0]); return 2;
		}
	}

	int fd = open(dev, (has_interval || has_mode || has_inject || has_thresh || do_clear || do_reset)
			   ? O_RDWR : O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "error: open(%s): %s\n", dev, strerror(errno));
		return 1;
	}

	if (has_interval || has_mode || has_thresh) {
		struct mftemp_config cfg;
		if (ioctl(fd, MFTEMP_IOC_GET_CONFIG, &cfg) < 0) {
			fprintf(stderr, "error: GET_CONFIG: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
		if (has_interval) cfg.sampling_interval_ms = interval_ms;
		if (has_mode) cfg.mode = mode;
		if (has_thresh) {
			cfg.min_mc = t_min;
			cfg.warn_mc = t_warn;
			cfg.crit_mc = t_crit;
		}
		if (ioctl(fd, MFTEMP_IOC_SET_CONFIG, &cfg) < 0) {
			fprintf(stderr, "error: SET_CONFIG: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
	}

	if (has_inject) {
		if (ioctl(fd, MFTEMP_IOC_INJECT_TEMP, &inject_mc) < 0) {
			fprintf(stderr, "error: INJECT_TEMP: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
	}
	if (do_clear) {
		const char *cmd = "inject=clear\n";
		if (write(fd, cmd, strlen(cmd)) < 0) {
			fprintf(stderr, "error: clear inject: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
	}
	if (do_reset) {
		if (ioctl(fd, MFTEMP_IOC_RESET_STATS) < 0) {
			fprintf(stderr, "error: RESET_STATS: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
	}

	if (do_stats) {
		struct mftemp_stats st;
		if (ioctl(fd, MFTEMP_IOC_GET_STATS, &st) < 0) {
			fprintf(stderr, "error: GET_STATS: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
		if (as_json) {
			printf("{\"total_samples\":%llu,\"alarm_events\":%llu,"
			       "\"last_min_mc\":%d,\"last_max_mc\":%d,"
			       "\"current_temp_mc\":%d,\"mode\":\"%s\"}\n",
			       (unsigned long long)st.total_samples,
			       (unsigned long long)st.alarm_events,
			       st.last_min_mc, st.last_max_mc,
			       st.current_temp_mc, mode_name(st.active_mode));
		} else {
			printf("samples=%llu alarms=%llu min=%.3fC max=%.3fC cur=%.3fC mode=%s\n",
			       (unsigned long long)st.total_samples,
			       (unsigned long long)st.alarm_events,
			       st.last_min_mc / 1000.0, st.last_max_mc / 1000.0,
			       st.current_temp_mc / 1000.0, mode_name(st.active_mode));
		}
		close(fd);
		return 0;
	}

	int loops = (watch_n > 0) ? watch_n : 1;
	struct mftemp_config cfg;
	memset(&cfg, 0, sizeof(cfg));
	if (ioctl(fd, MFTEMP_IOC_GET_CONFIG, &cfg) < 0)
		fprintf(stderr, "warn: GET_CONFIG: %s\n", strerror(errno));

	for (int i = 0; i < loops; i++) {
		struct mftemp_sample s;
		if (ioctl(fd, MFTEMP_IOC_GET_SAMPLE, &s) < 0) {
			fprintf(stderr, "error: GET_SAMPLE: %s\n", strerror(errno));
			close(fd);
			return 1;
		}
		int64_t hwmon_mc = 0;
		bool hwmon_ok = false;
		if (do_hwmon) {
			char hdir[256], tpath[300];
			if (mf_hwmon_find_by_name("virt_temp", hdir, sizeof(hdir)) == 0) {
				snprintf(tpath, sizeof(tpath), "%s/temp1_input", hdir);
				hwmon_ok = (mf_read_file_i64(tpath, &hwmon_mc) == 0);
			}
		}
		if (as_json) {
			printf("{\"seq\":%llu,\"timestamp_ns\":%llu,\"temp_mc\":%d,"
			       "\"temp_c\":%.3f,\"alarm_flags\":%u,\"mode\":\"%s\","
			       "\"interval_ms\":%u",
			       (unsigned long long)s.seq,
			       (unsigned long long)s.timestamp_ns,
			       s.temp_mc, s.temp_mc / 1000.0, s.alarm_flags,
			       mode_name(cfg.mode), cfg.sampling_interval_ms);
			if (do_hwmon)
				printf(",\"hwmon_ok\":%s,\"hwmon_temp_mc\":%lld",
				       hwmon_ok ? "true" : "false", (long long)hwmon_mc);
			printf("}\n");
		} else {
			printf("seq=%llu temp=%.3fC (%dmC) alarm=0x%x mode=%s interval=%ums",
			       (unsigned long long)s.seq, s.temp_mc / 1000.0, s.temp_mc,
			       s.alarm_flags, mode_name(cfg.mode), cfg.sampling_interval_ms);
			if (do_hwmon)
				printf(" hwmon=%s(%lldmC)", hwmon_ok ? "ok" : "missing",
				       (long long)hwmon_mc);
			printf("\n");
		}
		if (i + 1 < loops) {
			uint32_t ms = cfg.sampling_interval_ms ? cfg.sampling_interval_ms : 500U;
			struct timespec ts = { (time_t)(ms / 1000U), (long)(ms % 1000U) * 1000000L };
			nanosleep(&ts, NULL);
		}
	}

	close(fd);
	return 0;
}
