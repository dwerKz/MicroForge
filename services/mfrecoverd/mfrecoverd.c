/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <errno.h>
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_SERVICES 16
#define MAX_HISTORY 32

struct svc_entry {
	char name[64];
	char script[160];
	char pid_file[160];
	int max_hb_age_sec;
	int enabled;
	int quarantined;
	int64_t next_retry_ms;
	int backoff_sec;
	int64_t restart_ts[MAX_HISTORY];
	int restart_count;
	int failed_streak; /* restarts since the service was last healthy */
};

static volatile sig_atomic_t g_stop = 0;
static void on_term(int sig)
{
	(void)sig;
	g_stop = 1;
}

static int exec_restart_script(const char *script)
{
	pid_t pid = fork();

	if (pid < 0)
		return -errno;
	if (pid == 0) {
		char *const argv[] = {(char *)script, "restart", NULL};
		execv(script, argv);
		_exit(127);
	}
	int status = 0;
	if (waitpid(pid, &status, 0) < 0)
		return -errno;
	return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

static int load_conf(const char *path, struct svc_entry *list, int max_n)
{
	FILE *f = fopen(path, "r");
	char line[512];
	int n = 0;

	if (!f)
		return -errno;
	while (fgets(line, sizeof(line), f) && n < max_n) {
		if (line[0] == '#' || line[0] == '\n')
			continue;
		struct svc_entry *e = &list[n];
		memset(e, 0, sizeof(*e));
		if (sscanf(line, "%63s %159s %159s %d %d", e->name, e->script, e->pid_file,
			   &e->max_hb_age_sec, &e->enabled) == 5 &&
		    e->enabled) {
			e->backoff_sec = 2;
			n++;
		}
	}
	fclose(f);
	return n;
}

static int count_recent_restarts(struct svc_entry *e, int64_t now_ms, int window_sec)
{
	int64_t cutoff = now_ms - (int64_t)window_sec * 1000LL;
	int recent = 0;

	for (int i = 0; i < e->restart_count; i++) {
		if (e->restart_ts[i] >= cutoff)
			recent++;
	}
	return recent;
}

static void record_restart(struct svc_entry *e, int64_t now_ms)
{
	if (e->restart_count < MAX_HISTORY) {
		e->restart_ts[e->restart_count++] = now_ms;
	} else {
		memmove(&e->restart_ts[0], &e->restart_ts[1], (MAX_HISTORY - 1) * sizeof(int64_t));
		e->restart_ts[MAX_HISTORY - 1] = now_ms;
	}
}

int main(int argc, char **argv)
{
	const char *conf_path = "/etc/microforge/services.conf";
	const char *pid_file = "/run/microforge/mfrecoverd.pid";
	int max_restarts = 5, window_sec = 60, poll_sec = 2;
	bool once = false;

	static const struct option opts[] = {{"conf", required_argument, NULL, 'c'},
					     {"max-restarts", required_argument, NULL, 'r'},
					     {"window-sec", required_argument, NULL, 'w'},
					     {"poll-sec", required_argument, NULL, 's'},
					     {"pid-file", required_argument, NULL, 'p'},
					     {"once", no_argument, NULL, '1'},
					     {"help", no_argument, NULL, 'h'},
					     {NULL, 0, NULL, 0}};
	int opt;
	while ((opt = getopt_long(argc, argv, "c:r:w:s:p:1h", opts, NULL)) != -1) {
		switch (opt) {
		case 'c':
			conf_path = optarg;
			break;
		case 'r':
			max_restarts = atoi(optarg);
			break;
		case 'w':
			window_sec = atoi(optarg);
			break;
		case 's':
			poll_sec = atoi(optarg);
			break;
		case 'p':
			pid_file = optarg;
			break;
		case '1':
			once = true;
			break;
		case 'h':
			printf(
			    "Usage: %s [--conf P] [--max-restarts N] [--window-sec N] [--once]\n",
			    argv[0]);
			return 0;
		default:
			return 2;
		}
	}

	signal(SIGTERM, on_term);
	signal(SIGINT, on_term);
	mkdir("/run/microforge", 0755);
	mf_pidfile_write(pid_file);

	struct svc_entry svcs[MAX_SERVICES];
	int count = load_conf(conf_path, svcs, MAX_SERVICES);
	if (count < 0) {
		fprintf(stderr, "error: load_conf(%s): %s\n", conf_path, strerror(-count));
		unlink(pid_file);
		return 1;
	}
	mf_log_send("mfrecoverd", "INFO", "SERVICE_STARTED", "recovery supervisor active");

	while (!g_stop) {
		mf_heartbeat_touch("mfrecoverd");

		for (int i = 0; i < count; i++) {
			struct svc_entry *e = &svcs[i];
			if (e->quarantined)
				continue;

			pid_t pid = -1, hb_pid = -1;
			int64_t hb_ms = 0;
			mf_pidfile_read(e->pid_file, &pid);
			bool alive = mf_pid_alive(pid);
			bool hb_found = mf_heartbeat_read(e->name, &hb_ms, &hb_pid) == 0;
			/* read the clock last: restarting an earlier service takes a while */
			int64_t now_ms = mf_monotonic_ms();
			bool hb_ok = hb_found && hb_pid == pid && now_ms >= hb_ms &&
				     (now_ms - hb_ms) <= (int64_t)e->max_hb_age_sec * 1000LL;

			if (alive && hb_ok) {
				e->backoff_sec = 2;
				e->failed_streak = 0;
				continue;
			}
			if (now_ms < e->next_retry_ms)
				continue;

			int recent = count_recent_restarts(e, now_ms, window_sec);
			/* the window catches flapping, the streak catches a dead service */
			if (recent >= max_restarts || e->failed_streak >= max_restarts) {
				char det[160];
				snprintf(det, sizeof(det), "service=%.63s restarts=%d window_s=%d",
					 e->name,
					 recent > e->failed_streak ? recent : e->failed_streak,
					 window_sec);
				mf_log_send("mfrecoverd", "CRIT", "SERVICE_QUARANTINED", det);
				e->quarantined = 1;
				continue;
			}

			char det[192];
			snprintf(det, sizeof(det), "service=%.63s alive=%d hb_ok=%d attempt=%d",
				 e->name, alive ? 1 : 0, hb_ok ? 1 : 0, recent + 1);
			mf_log_send("mfrecoverd", "WARN", "SERVICE_FAILED", det);

			int rc = exec_restart_script(e->script);
			record_restart(e, now_ms);
			e->failed_streak++;
			if (rc == 0) {
				snprintf(det, sizeof(det), "service=%.63s backoff_s=%d", e->name,
					 e->backoff_sec);
				mf_log_send("mfrecoverd", "INFO", "SERVICE_RESTARTED", det);
			} else {
				snprintf(det, sizeof(det), "service=%.63s rc=%d backoff_s=%d",
					 e->name, rc, e->backoff_sec);
				mf_log_send("mfrecoverd", "ERROR", "SERVICE_RESTART_FAILED", det);
			}
			e->next_retry_ms = now_ms + (int64_t)e->backoff_sec * 1000LL;
			e->backoff_sec = (e->backoff_sec * 2 > 30) ? 30 : (e->backoff_sec * 2);
		}

		if (once)
			break;
		sleep((unsigned int)(poll_sec > 0 ? poll_sec : 2));
	}

	unlink(pid_file);
	return 0;
}
