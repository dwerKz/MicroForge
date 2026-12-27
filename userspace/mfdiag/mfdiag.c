/* SPDX-License-Identifier: MIT */
#include "mfcommon.h"

#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct diag_item {
	const char *name;
	bool ok;
	char detail[320];
};

static bool module_loaded(const char *mod)
{
	FILE *f = fopen("/proc/modules", "r");
	char line[256];
	size_t n = strlen(mod);

	if (!f)
		return false;
	while (fgets(line, sizeof(line), f)) {
		if (strncmp(line, mod, n) == 0 && line[n] == ' ') {
			fclose(f);
			return true;
		}
	}
	fclose(f);
	return false;
}

static bool path_exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

int main(int argc, char **argv)
{
	bool as_json = false;
	static const struct option opts[] = {
		{ "json", no_argument, NULL, 'j' },
		{ "help", no_argument, NULL, 'h' },
		{ NULL, 0, NULL, 0 }
	};
	int opt;
	while ((opt = getopt_long(argc, argv, "jh", opts, NULL)) != -1) {
		if (opt == 'j') as_json = true;
		else if (opt == 'h') {
			printf("Usage: %s [--json]\n", argv[0]);
			return 0;
		} else return 2;
	}

	struct diag_item items[12];
	int n = 0;
	char buf[256], hdir[256];

	items[n].name = "dt_microforge_bus";
	items[n].ok = path_exists("/proc/device-tree/microforge-bus");
	snprintf(items[n].detail, sizeof(items[n].detail),
		 items[n].ok ? "present" : "missing (did you pass -dtb microforge-virt.dtb?)");
	n++;

	static const char *const dt_nodes[] = {
		"virtual-temp-sensor", "virtual-gpio", "virtual-watchdog"
	};
	static const char *const dt_labels[] = {
		"dt_virt_temp", "dt_virt_gpio", "dt_virt_wdt"
	};
	for (int i = 0; i < 3; i++) {
		char p[256];
		snprintf(p, sizeof(p), "/proc/device-tree/microforge-bus/%s/compatible", dt_nodes[i]);
		items[n].name = dt_labels[i];
		items[n].ok = (mf_read_file_str(p, buf, sizeof(buf)) > 0);
		snprintf(items[n].detail, sizeof(items[n].detail), "%s",
			 items[n].ok ? buf : "missing");
		n++;
	}

	static const char *const mods[] = { "virt_temp", "virt_gpio", "virt_wdt" };
	static const char *const mlabels[] = { "mod_virt_temp", "mod_virt_gpio", "mod_virt_wdt" };
	for (int i = 0; i < 3; i++) {
		items[n].name = mlabels[i];
		items[n].ok = module_loaded(mods[i]);
		snprintf(items[n].detail, sizeof(items[n].detail), "%s",
			 items[n].ok ? "loaded" : "not loaded");
		n++;
	}

	items[n].name = "dev_mftemp0";
	items[n].ok = path_exists(MF_TEMP_DEV_DEFAULT);
	snprintf(items[n].detail, sizeof(items[n].detail), "%s", MF_TEMP_DEV_DEFAULT);
	n++;

	items[n].name = "hwmon_virt_temp";
	items[n].ok = (mf_hwmon_find_by_name("virt_temp", hdir, sizeof(hdir)) == 0);
	snprintf(items[n].detail, sizeof(items[n].detail), "%s", items[n].ok ? hdir : "missing");
	n++;

	uint32_t lines = 0;
	items[n].name = "gpiochip_virtual";
	items[n].ok = (mf_gpiochip_find_by_label(MF_GPIO_LABEL_DEFAULT, buf, sizeof(buf), &lines) == 0);
	if (items[n].ok)
		snprintf(items[n].detail, sizeof(items[n].detail), "%s (%u lines)", buf, lines);
	else
		snprintf(items[n].detail, sizeof(items[n].detail), "missing");
	n++;

	items[n].name = "dev_watchdog0";
	items[n].ok = path_exists(MF_WDT_DEV_DEFAULT) || path_exists("/dev/watchdog");
	snprintf(items[n].detail, sizeof(items[n].detail), "%s",
		 items[n].ok ? MF_WDT_DEV_DEFAULT : "missing");
	n++;

	items[n].name = "mflogd_socket";
	items[n].ok = path_exists(MF_LOG_SOCK_PATH);
	snprintf(items[n].detail, sizeof(items[n].detail), "%s",
		 items[n].ok ? MF_LOG_SOCK_PATH : "missing");
	n++;

	int failed = 0;
	if (as_json) printf("{\"checks\":[");
	for (int i = 0; i < n; i++) {
		if (!items[i].ok) failed++;
		if (as_json) {
			char esc[640];
			mf_json_escape(items[i].detail, esc, sizeof(esc));
			printf("%s{\"name\":\"%s\",\"ok\":%s,\"detail\":\"%s\"}",
			       i ? "," : "", items[i].name, items[i].ok ? "true" : "false", esc);
		} else {
			printf("[%s] %-20s %s\n", items[i].ok ? "PASS" : "FAIL",
			       items[i].name, items[i].detail);
		}
	}
	if (as_json)
		printf("],\"total\":%d,\"failed\":%d,\"ok\":%s}\n",
		       n, failed, failed == 0 ? "true" : "false");
	else
		printf("Diagnostics: %d/%d passed\n", n - failed, n);

	return (failed == 0) ? 0 : 1;
}
