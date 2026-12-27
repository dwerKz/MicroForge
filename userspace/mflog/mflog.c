/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool match_field(const char *line, const char *key, const char *want)
{
	char needle[128];

	if (!want || want[0] == '\0')
		return true;
	snprintf(needle, sizeof(needle), "\"%s\":\"%s\"", key, want);
	return strstr(line, needle) != NULL;
}

int main(int argc, char **argv)
{
	const char *log_file = MF_LOG_FILE_DEFAULT;
	const char *sev_filter = NULL, *svc_filter = NULL;
	int tail = 50;
	bool send_mode = false;

	static const struct option opts[] = {
		{ "file",     required_argument, NULL, 'f' },
		{ "severity", required_argument, NULL, 's' },
		{ "service",  required_argument, NULL, 'S' },
		{ "tail",     required_argument, NULL, 'n' },
		{ "send",     no_argument,       NULL, 'e' },
		{ "help",     no_argument,       NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int opt;
	while ((opt = getopt_long(argc, argv, "f:s:S:n:eh", opts, NULL)) != -1) {
		switch (opt) {
		case 'f': log_file = optarg; break;
		case 's': sev_filter = optarg; break;
		case 'S': svc_filter = optarg; break;
		case 'n': tail = atoi(optarg); break;
		case 'e': send_mode = true; break;
		case 'h':
			printf("Usage: %s [--file P] [--severity SEV] [--service SVC] [--tail N]\n"
			       "       %s --send <service> <severity> <event> <detail>\n",
			       argv[0], argv[0]);
			return 0;
		default: return 2;
		}
	}

	if (send_mode) {
		if (argc - optind < 4) {
			fprintf(stderr, "error: --send requires <service> <severity> <event> <detail>\n");
			return 2;
		}
		int ret = mf_log_send(argv[optind], argv[optind + 1],
				      argv[optind + 2], argv[optind + 3]);
		if (ret < 0) {
			fprintf(stderr, "error: mf_log_send: %s\n", strerror(-ret));
			return 1;
		}
		return 0;
	}

	FILE *f = fopen(log_file, "r");
	if (!f) {
		fprintf(stderr, "error: fopen(%s): %s\n", log_file, strerror(errno));
		return 1;
	}

	if (tail <= 0) tail = 50;
	if (tail > 1000) tail = 1000;
	char **ring = calloc((size_t)tail, sizeof(char *));
	if (!ring) {
		fclose(f);
		return 1;
	}

	char line[8192];
	int count = 0;
	while (fgets(line, sizeof(line), f)) {
		if (!match_field(line, "severity", sev_filter))
			continue;
		if (!match_field(line, "service", svc_filter))
			continue;
		size_t idx = (size_t)(count % tail);
		free(ring[idx]);
		ring[idx] = strdup(line);
		count++;
	}
	fclose(f);

	int start = (count > tail) ? (count - tail) : 0;
	for (int i = start; i < count; i++) {
		char *s = ring[i % tail];
		if (s) {
			fputs(s, stdout);
			free(s);
			ring[i % tail] = NULL;
		}
	}
	free(ring);
	return 0;
}
