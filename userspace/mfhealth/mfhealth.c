/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct cpu_times {
	unsigned long long total;
	unsigned long long idle;
};

static int read_cpu_times(struct cpu_times *out)
{
	FILE *f = fopen("/proc/stat", "r");
	unsigned long long user = 0, nice = 0, sys = 0, idle = 0, iow = 0, irq = 0, sirq = 0, steal = 0;

	if (!f)
		return -1;
	if (fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
		   &user, &nice, &sys, &idle, &iow, &irq, &sirq, &steal) < 4) {
		fclose(f);
		return -1;
	}
	fclose(f);
	out->idle = idle + iow;
	out->total = user + nice + sys + idle + iow + irq + sirq + steal;
	return 0;
}

static int read_meminfo(unsigned long long *total_kb, unsigned long long *avail_kb)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char line[128];

	if (!f)
		return -1;
	*total_kb = 0;
	*avail_kb = 0;
	while (fgets(line, sizeof(line), f)) {
		sscanf(line, "MemTotal: %llu kB", total_kb);
		sscanf(line, "MemAvailable: %llu kB", avail_kb);
	}
	fclose(f);
	return (*total_kb > 0) ? 0 : -1;
}

int main(int argc, char **argv)
{
	bool as_json = false, strict = false;
	int sample_ms = 200;
	static const char *const svcs[] = { "mflogd", "mfhwmond", "mfhealthd", "mfrecoverd" };

	static const struct option opts[] = {
		{ "sample-ms", required_argument, NULL, 's' },
		{ "json",      no_argument,       NULL, 'j' },
		{ "strict",    no_argument,       NULL, 'S' },
		{ "help",      no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int opt;
	while ((opt = getopt_long(argc, argv, "s:jSh", opts, NULL)) != -1) {
		switch (opt) {
		case 's': sample_ms = atoi(optarg); break;
		case 'j': as_json = true; break;
		case 'S': strict = true; break;
		case 'h':
			printf("Usage: %s [--sample-ms N] [--json] [--strict]\n", argv[0]);
			return 0;
		default: return 2;
		}
	}

	struct cpu_times c1 = {0}, c2 = {0};
	read_cpu_times(&c1);
	int wait_ms = (sample_ms > 0) ? sample_ms : 200;
	struct timespec ts = { wait_ms / 1000, (long)(wait_ms % 1000) * 1000000L };
	nanosleep(&ts, NULL);
	read_cpu_times(&c2);

	unsigned long long dtotal = (c2.total > c1.total) ? (c2.total - c1.total) : 1;
	unsigned long long didle = (c2.idle >= c1.idle) ? (c2.idle - c1.idle) : 0;
	double cpu_pct = 100.0 * (double)(dtotal - didle) / (double)dtotal;

	unsigned long long mtotal = 0, mavail = 0;
	read_meminfo(&mtotal, &mavail);
	double mem_used_pct = mtotal ? (100.0 * (double)(mtotal - mavail) / (double)mtotal) : 0.0;

	char loadbuf[64] = "0", upbuf[64] = "0";
	mf_read_file_str("/proc/loadavg", loadbuf, sizeof(loadbuf));
	mf_read_file_str("/proc/uptime", upbuf, sizeof(upbuf));

	int64_t now_ms = mf_monotonic_ms();
	bool degraded = false;

	if (as_json) {
		printf("{\"cpu_pct\":%.2f,\"mem_total_kb\":%llu,\"mem_avail_kb\":%llu,"
		       "\"mem_used_pct\":%.2f,\"uptime\":\"%s\",\"loadavg\":\"%s\",\"services\":[",
		       cpu_pct, mtotal, mavail, mem_used_pct, upbuf, loadbuf);
	} else {
		printf("cpu=%.1f%% mem=%.1f%% (%llu/%llu kB free) uptime=%s\n",
		       cpu_pct, mem_used_pct, mavail, mtotal, upbuf);
	}

	for (size_t i = 0; i < 4; i++) {
		char pfile[128];
		pid_t pid = -1, hb_pid = -1;
		int64_t hb_ms = -1;
		snprintf(pfile, sizeof(pfile), "/run/microforge/%s.pid", svcs[i]);
		mf_pidfile_read(pfile, &pid);
		bool alive = mf_pid_alive(pid);
		bool has_hb = (mf_heartbeat_read(svcs[i], &hb_ms, &hb_pid) == 0);
		int64_t hb_age = has_hb ? (now_ms - hb_ms) : -1;
		bool ok = alive && has_hb && hb_pid == pid && hb_age >= 0 && hb_age < 30000;
		if (!ok) degraded = true;

		if (as_json) {
			printf("%s{\"name\":\"%s\",\"pid\":%ld,\"alive\":%s,"
			       "\"hb_age_ms\":%lld,\"ok\":%s}",
			       i ? "," : "", svcs[i], (long)pid,
			       alive ? "true" : "false", (long long)hb_age,
			       ok ? "true" : "false");
		} else {
			printf("  service %-11s pid=%-6ld alive=%d hb_age_ms=%-6lld [%s]\n",
			       svcs[i], (long)pid, alive ? 1 : 0, (long long)hb_age,
			       ok ? "OK" : "DEGRADED");
		}
	}

	if (as_json)
		printf("],\"healthy\":%s}\n", degraded ? "false" : "true");

	return (strict && degraded) ? 1 : 0;
}
