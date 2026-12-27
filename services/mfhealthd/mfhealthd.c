/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static void on_term(int sig) { (void)sig; g_stop = 1; }

static int sample_cpu(unsigned long long *total, unsigned long long *idle)
{
	FILE *f = fopen("/proc/stat", "r");
	unsigned long long u = 0, ni = 0, s = 0, id = 0, io = 0, ir = 0, si = 0, st = 0;

	if (!f) return -1;
	if (fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
		   &u, &ni, &s, &id, &io, &ir, &si, &st) < 4) {
		fclose(f);
		return -1;
	}
	fclose(f);
	*idle = id + io;
	*total = u + ni + s + id + io + ir + si + st;
	return 0;
}

static double sample_mem_used_pct(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char line[128];
	unsigned long long tot = 0, avail = 0;

	if (!f) return 0.0;
	while (fgets(line, sizeof(line), f)) {
		sscanf(line, "MemTotal: %llu kB", &tot);
		sscanf(line, "MemAvailable: %llu kB", &avail);
	}
	fclose(f);
	return tot ? (100.0 * (double)(tot - avail) / (double)tot) : 0.0;
}

int main(int argc, char **argv)
{
	int interval_ms = 2000;
	int mem_warn_pct = 85, cpu_warn_pct = 90;
	const char *pid_file = "/run/microforge/mfhealthd.pid";

	static const struct option opts[] = {
		{ "interval-ms",  required_argument, NULL, 'i' },
		{ "mem-warn-pct", required_argument, NULL, 'm' },
		{ "cpu-warn-pct", required_argument, NULL, 'c' },
		{ "pid-file",     required_argument, NULL, 'p' },
		{ "help",         no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int opt;
	while ((opt = getopt_long(argc, argv, "i:m:c:p:h", opts, NULL)) != -1) {
		switch (opt) {
		case 'i': interval_ms = atoi(optarg); break;
		case 'm': mem_warn_pct = atoi(optarg); break;
		case 'c': cpu_warn_pct = atoi(optarg); break;
		case 'p': pid_file = optarg; break;
		case 'h':
			printf("Usage: %s [--interval-ms N] [--mem-warn-pct N] [--cpu-warn-pct N]\n", argv[0]);
			return 0;
		default: return 2;
		}
	}

	signal(SIGTERM, on_term);
	signal(SIGINT, on_term);
	mkdir("/run/microforge", 0755);
	mf_pidfile_write(pid_file);
	mf_log_send("mfhealthd", "INFO", "SERVICE_STARTED", "system health monitor active");

	unsigned long long pt = 0, pi = 0;
	sample_cpu(&pt, &pi);

	while (!g_stop) {
		mf_heartbeat_touch("mfhealthd");
		int sleep_ms = (interval_ms > 0) ? interval_ms : 2000;
		struct timespec ts = { sleep_ms / 1000, (long)(sleep_ms % 1000) * 1000000L };
		nanosleep(&ts, NULL);
		if (g_stop) break;

		unsigned long long ct = 0, ci = 0;
		sample_cpu(&ct, &ci);
		unsigned long long dt = (ct > pt) ? (ct - pt) : 1;
		unsigned long long di = (ci >= pi) ? (ci - pi) : 0;
		double cpu_pct = 100.0 * (double)(dt - di) / (double)dt;
		pt = ct;
		pi = ci;

		double mem_pct = sample_mem_used_pct();
		char json[256];
		snprintf(json, sizeof(json),
			 "{\"ts_mono_ms\":%lld,\"cpu_pct\":%.2f,\"mem_used_pct\":%.2f}\n",
			 (long long)mf_monotonic_ms(), cpu_pct, mem_pct);
		mf_write_file_atomic(MF_HEALTH_JSON_PATH, json);

		if (mem_pct >= (double)mem_warn_pct) {
			char det[64];
			snprintf(det, sizeof(det), "mem_used_pct=%.1f", mem_pct);
			mf_log_send("mfhealthd", "WARN", "MEM_HIGH", det);
		}
		if (cpu_pct >= (double)cpu_warn_pct) {
			char det[64];
			snprintf(det, sizeof(det), "cpu_pct=%.1f", cpu_pct);
			mf_log_send("mfhealthd", "WARN", "CPU_HIGH", det);
		}
	}

	unlink(pid_file);
	return 0;
}
