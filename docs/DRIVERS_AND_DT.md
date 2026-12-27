# Kernel Drivers & Device Tree Integration

## Device Tree Mechanism

There is no hand-written `virt.dts`. `scripts/build_dtb.sh` runs QEMU with `-machine virt,dumpdtb=base-virt.dtb` using the exact `-cpu`, `-m`, and `-smp` values from `configs/versions.env`, compiles `dts/microforge-virt-overlay.dts` (`target-path = "/"`), and merges it with `fdtoverlay`.

QEMU does not emulate anything at made-up MMIO addresses, so all three MicroForge DT nodes live under a zero-address `simple-bus` (`microforge-bus`) without `reg` properties.

## Kernel APIs Used

* **`virt_temp`:** `platform_driver`, `of_property_read_*`, `alloc_chrdev_region`, `cdev_*`, `class_create` (guarded for 6.4+), `device_create_with_groups`, `unlocked_ioctl`, `poll_wait`, `hwmon_device_register_with_info` (paired with `hwmon_device_unregister`), `nonseekable_open`, `INIT_DELAYED_WORK`, `mutex`.
* **`virt_gpio`:** `platform_driver`, `of_property_read_*`, `devm_gpiochip_add_data`, `devm_irq_domain_create_sim`, `irq_sim_fire`, `irq_get_trigger_type`, `spin_lock_irqsave`.
* **`virt_wdt`:** `platform_driver`, `of_property_read_*`, `devm_watchdog_register_device`, `timer_setup`, `mod_timer`, `timer_delete_sync` (guarded for 6.2+), `sysfs_notify`, `atomic64_t`.
* The `LINUX_VERSION_CODE` guards for versions other than 6.6 are untested.
