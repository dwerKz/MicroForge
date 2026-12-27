# Userspace API & Services Reference

* **`mfsensor`:** Interacts with `/dev/mftemp0` via `mftemp_uapi.h` (`MFTEMP_IOC_GET_SAMPLE`, `GET_CONFIG`, `SET_CONFIG`, `INJECT_TEMP`, `GET_STATS`, `RESET_STATS`) and verifies `/sys/class/hwmon/hwmon*/temp1_input`.
* **`mfgpio`:** Auto-discovers `/dev/gpiochipN` with label `microforge-virt-gpio`, uses Linux GPIO v2 chardev ioctls (`GPIO_V2_GET_LINEINFO_IOCTL`, `GPIO_V2_GET_LINE_IOCTL`, `GPIO_V2_LINE_GET_VALUES_IOCTL`, `GPIO_V2_LINE_SET_VALUES_IOCTL`), and drives simulated input edges via sysfs `pin_stimulus`. Note: releasing a requested output line fd leaves the simulated direction/state latched inside `virt_gpio`.
* **`mfhealth`:** Reads `/proc/stat`, `/proc/meminfo`, `/proc/loadavg`, `/proc/uptime`, PID files, and heartbeat timestamps under `/run/microforge/hb/`.
* **`mfdiag`:** Verifies DT nodes, loaded modules, device nodes, hwmon, gpiochip, watchdog, and `mflogd` socket.
* **`mflog`:** Reads/filters NDJSON logs (`/var/log/microforge/events.ndjson`) using an in-memory tail ring buffer, or sends test events with `--send`.
* **System services:** `mflogd` (rotating NDJSON over `/run/microforge/log.sock`), `mfhwmond` (temp thresholds with 2 C hysteresis + GPIO edge watcher), `mfhealthd` (system metric thresholds + `health.json`), `mfrecoverd` (`fork`/`execv` restarts with max 5 restarts/60s and exponential backoff 2s->30s).
