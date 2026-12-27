/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_rotate = 0;

static void on_term(int sig) { (void)sig; g_stop = 1; }
static void on_hup(int sig)  { (void)sig; g_rotate = 1; }

static void rotate_files(const char *path)
{
	char oldp[320], newp[320];

	for (int i = 2; i >= 1; i--) {
		snprintf(oldp, sizeof(oldp), "%s.%d", path, i);
		snprintf(newp, sizeof(newp), "%s.%d", path, i + 1);
		rename(oldp, newp);
	}
	snprintf(newp, sizeof(newp), "%s.1", path);
	rename(path, newp);
}

static FILE *open_log_file(const char *path)
{
	FILE *f = fopen(path, "a");

	if (!f) {
		f = fopen("/tmp/microforge-events.ndjson", "a");
	}
	if (f)
		setvbuf(f, NULL, _IOLBF, 0);
	return f;
}

int main(int argc, char **argv)
{
	const char *sock_path = MF_LOG_SOCK_PATH;
	const char *log_file = MF_LOG_FILE_DEFAULT;
	const char *pid_file = "/run/microforge/mflogd.pid";
	long max_bytes = 1048576L;

	static const struct option opts[] = {
		{ "socket",    required_argument, NULL, 's' },
		{ "log-file",  required_argument, NULL, 'l' },
		{ "max-bytes", required_argument, NULL, 'm' },
		{ "pid-file",  required_argument, NULL, 'p' },
		{ "help",      no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int opt;
	while ((opt = getopt_long(argc, argv, "s:l:m:p:h", opts, NULL)) != -1) {
		switch (opt) {
		case 's': sock_path = optarg; break;
		case 'l': log_file = optarg; break;
		case 'm': max_bytes = atol(optarg); break;
		case 'p': pid_file = optarg; break;
		case 'h':
			printf("Usage: %s [--socket P] [--log-file P] [--max-bytes N] [--pid-file P]\n", argv[0]);
			return 0;
		default: return 2;
		}
	}
	if (max_bytes < 4096L)
		max_bytes = 1048576L;

	signal(SIGTERM, on_term);
	signal(SIGINT, on_term);
	signal(SIGHUP, on_hup);

	mkdir("/run/microforge", 0755);
	mkdir("/var/log/microforge", 0755);
	mf_pidfile_write(pid_file);

	unlink(sock_path);
	int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		perror("socket");
		unlink(pid_file);
		return 1;
	}
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, sock_path, sizeof(addr.sun_path) - 1);
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		perror("bind");
		close(fd);
		unlink(pid_file);
		return 1;
	}
	chmod(sock_path, 0660);

	FILE *lf = open_log_file(log_file);
	uint64_t seq = 0;

	/* Log daemon startup directly */
	if (lf) {
		char iso[32];
		mf_iso_utc_now(iso, sizeof(iso));
		fprintf(lf, "{\"ts_iso\":\"%s\",\"ts_mono_ms\":%lld,\"seq\":%llu,"
			    "\"severity\":\"INFO\",\"service\":\"mflogd\","
			    "\"event\":\"SERVICE_STARTED\",\"detail\":\"pid=%ld\"}\n",
			iso, (long long)mf_monotonic_ms(), (unsigned long long)(++seq),
			(long)getpid());
	}

	while (!g_stop) {
		mf_heartbeat_touch("mflogd");
		struct pollfd pfd = { .fd = fd, .events = POLLIN };
		int pr = poll(&pfd, 1, 1000);

		if (g_rotate) {
			g_rotate = 0;
			if (lf) fclose(lf);
			rotate_files(log_file);
			lf = open_log_file(log_file);
		}
		if (pr <= 0)
			continue;

		char buf[MF_MAX_LOG_DGRAM];
		ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
		if (n <= 0)
			continue;
		buf[n] = '\0';

		/* Format: severity|service|event|detail */
		char *sev = buf;
		char *svc = strchr(sev, '|');
		char *evt = NULL, *det = NULL;
		if (svc) { *svc++ = '\0'; evt = strchr(svc, '|'); }
		if (evt) { *evt++ = '\0'; det = strchr(evt, '|'); }
		if (det) { *det++ = '\0'; }

		char e_sev[128] = {0}, e_svc[128] = {0}, e_evt[256] = {0}, e_det[6144] = {0}, iso[32] = {0};
		mf_json_escape(sev, e_sev, sizeof(e_sev));
		mf_json_escape(svc ? svc : "unknown", e_svc, sizeof(e_svc));
		mf_json_escape(evt ? evt : "EVENT", e_evt, sizeof(e_evt));
		mf_json_escape(det ? det : "", e_det, sizeof(e_det));
		mf_iso_utc_now(iso, sizeof(iso));

		if (lf) {
			struct stat st;
			if (fstat(fileno(lf), &st) == 0 && st.st_size >= max_bytes) {
				fclose(lf);
				rotate_files(log_file);
				lf = open_log_file(log_file);
			}
			if (lf) {
				fprintf(lf, "{\"ts_iso\":\"%s\",\"ts_mono_ms\":%lld,\"seq\":%llu,"
					    "\"severity\":\"%s\",\"service\":\"%s\","
					    "\"event\":\"%s\",\"detail\":\"%s\"}\n",
					iso, (long long)mf_monotonic_ms(),
					(unsigned long long)(++seq),
					e_sev, e_svc, e_evt, e_det);
			}
		}
	}

	if (lf) fclose(lf);
	close(fd);
	unlink(sock_path);
	unlink(pid_file);
	return 0;
}
