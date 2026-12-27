# MicroForge Linux: Architecture Overview

## High-Level System Architecture

```text
+-------------------------------------------------------------------------+
|                        Windows 11 Host / WSL2 Ubuntu                    |
|   Buildroot (BR2_EXTERNAL) | GCC aarch64 | GDB | Python pytest | Docker |
+------------------------------------+------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|                      QEMU aarch64 -machine virt                         |
|                                                                         |
|  [Emulated by QEMU]              [Simulated in the kernel]              |
|  - PL011 UART (ttyAMA0)          - microforge,virt-temp (delayed_work)  |
|  - virtio-blk vda (mfroot ro)    - microforge,virt-gpio (irq_sim)       |
|  - virtio-blk vdb (mfdata rw)    - microforge,virt-wdt  (timer_list)    |
|  - virtio-net (SLIRP DHCP)                                              |
|  - PL061 GPIO (reserved)                                                |
+------------------------------------+------------------------------------+
                                     |
                    Flattened Device Tree (microforge-virt.dtb)
                                     |
+------------------------------------v------------------------------------+
|                            Linux Kernel (C)                             |
|  virt_temp.ko       -> /dev/mftemp0 (cdev/ioctl/poll) + hwmon sysfs     |
|  virt_gpio.ko       -> /dev/gpiochipN (GPIO v2 ABI) + pin_stimulus      |
|  virt_wdt.ko        -> /dev/watchdog0 (Watchdog Core) + sysfs           |
+------------------------------------+------------------------------------+
                                     |
                      Standard Linux Syscalls & UAPI
                                     |
+------------------------------------v------------------------------------+
|                             Userspace (C11)                             |
|  CLIs:    mfsensor | mfgpio | mfhealth | mfdiag | mflog                 |
|  Daemons: mflogd (AF_UNIX NDJSON) <- mfhwmond | mfhealthd | mfrecoverd  |
+-------------------------------------------------------------------------+
```

## Boot Sequence

```text
QEMU virt startup (Image + microforge-virt.dtb + vda + vdb + virtio-net)
   |
   +--> Linux kernel init (GIC, Timer, PL011, virtio, DT microforge-bus)
   |
   +--> Mount /dev/vda (ext4 ro) -> /sbin/init (BusyBox)
   |       |
   |       +--> /etc/inittab mounts /proc, /sys, /dev, /tmp, /run, debugfs
   |       +--> S05storage   : fsck + mount /dev/vdb -> /var/lib/microforge
   |       +--> S10modules   : modprobe virt_temp, virt_gpio, virt_wdt
   |       +--> S20network   : eth0 up + udhcpc (SLIRP)
   |       +--> S30mflogd    : /run/microforge/log.sock + events.ndjson
   |       +--> S35mfhwmond  : polls mftemp0 + gpiochip edge events
   |       +--> S40mfhealthd : tracks CPU/RAM -> /run/microforge/health.json
   |       +--> S50mfrecoverd: monitors PID + heartbeats (bounded backoff)
   |       +--> S99ready     : prints [MICROFORGE-READY] + runs mfdiag
   |
   +--> ttyAMA0 serial login (root / microforge)
```
