// SPDX-License-Identifier: GPL-2.0-only
/*
 * MicroForge virtual watchdog, built on the watchdog core and a kernel timer.
 *
 * The timer runs inside the guest, so this covers the /dev/watchdog0 API and
 * the timeout policies, but cannot catch a CPU locked up with interrupts off.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/watchdog.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/atomic.h>
#include <linux/reboot.h>
#include <linux/ktime.h>
#include <linux/version.h>
#include <linux/workqueue.h>

#include "virt_wdt_core.h"

#define DRV_NAME	"microforge_virt_wdt"

enum virt_wdt_policy {
	MF_WDT_POLICY_EVENT_ONLY = 0,
	MF_WDT_POLICY_PANIC = 1,
	MF_WDT_POLICY_RESTART = 2,
};

static bool nowayout = WATCHDOG_NOWAYOUT;
module_param(nowayout, bool, 0444);
MODULE_PARM_DESC(nowayout, "Watchdog cannot be stopped once started");

static char *policy_override;
module_param(policy_override, charp, 0444);
MODULE_PARM_DESC(policy_override, "Override DT timeout policy: event-only|panic|restart");

struct virt_wdt_priv {
	struct device *dev;
	struct watchdog_device wdd;
	struct timer_list timer;
	struct work_struct notify_work;
	enum virt_wdt_policy policy;
	unsigned long expires_jiffies;
	atomic_t active;
	atomic64_t ping_count;
	atomic64_t timeout_count;
	atomic64_t last_timeout_ns;
};

static const char *policy_to_str(enum virt_wdt_policy p)
{
	switch (p) {
	case MF_WDT_POLICY_PANIC:
		return "panic";
	case MF_WDT_POLICY_RESTART:
		return "restart";
	default:
		return "event-only";
	}
}

static int parse_policy(const char *s, enum virt_wdt_policy *out)
{
	if (sysfs_streq(s, "event-only")) {
		*out = MF_WDT_POLICY_EVENT_ONLY;
		return 0;
	}
	if (sysfs_streq(s, "panic")) {
		*out = MF_WDT_POLICY_PANIC;
		return 0;
	}
	if (sysfs_streq(s, "restart")) {
		*out = MF_WDT_POLICY_RESTART;
		return 0;
	}
	return -EINVAL;
}

/* sysfs_notify() can sleep, so it cannot run from the timer callback */
static void virt_wdt_notify_fn(struct work_struct *work)
{
	struct virt_wdt_priv *priv = container_of(work, struct virt_wdt_priv, notify_work);

	sysfs_notify(&priv->dev->kobj, NULL, "expired_count");
}

static void virt_wdt_timer_fn(struct timer_list *t)
{
	struct virt_wdt_priv *priv = from_timer(priv, t, timer);

	atomic64_inc(&priv->timeout_count);
	atomic64_set(&priv->last_timeout_ns, ktime_to_ns(ktime_get_real()));
	atomic_set(&priv->active, 0);

	dev_crit(priv->dev,
		 "virtual watchdog EXPIRED (policy=%s, timeouts=%lld)\n",
		 policy_to_str(priv->policy),
		 (long long)atomic64_read(&priv->timeout_count));

	schedule_work(&priv->notify_work);

	switch (priv->policy) {
	case MF_WDT_POLICY_PANIC:
		panic("MicroForge virt_wdt timeout expired");
		break;
	case MF_WDT_POLICY_RESTART:
		emergency_restart();
		break;
	case MF_WDT_POLICY_EVENT_ONLY:
	default:
		break;
	}
}

static int virt_wdt_start(struct watchdog_device *wdd)
{
	struct virt_wdt_priv *priv = watchdog_get_drvdata(wdd);
	unsigned long exp = jiffies + msecs_to_jiffies(wdd->timeout * 1000U);

	WRITE_ONCE(priv->expires_jiffies, exp);
	atomic_set(&priv->active, 1);
	mod_timer(&priv->timer, exp);
	dev_info(priv->dev, "started (timeout=%us, policy=%s)\n",
		 wdd->timeout, policy_to_str(priv->policy));
	return 0;
}

static int virt_wdt_stop(struct watchdog_device *wdd)
{
	struct virt_wdt_priv *priv = watchdog_get_drvdata(wdd);

	atomic_set(&priv->active, 0);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 2, 0)
	timer_delete_sync(&priv->timer);
#else
	del_timer_sync(&priv->timer);
#endif
	dev_info(priv->dev, "stopped cleanly\n");
	return 0;
}

static int virt_wdt_ping(struct watchdog_device *wdd)
{
	struct virt_wdt_priv *priv = watchdog_get_drvdata(wdd);
	unsigned long exp = jiffies + msecs_to_jiffies(wdd->timeout * 1000U);

	WRITE_ONCE(priv->expires_jiffies, exp);
	atomic_set(&priv->active, 1);
	atomic64_inc(&priv->ping_count);
	mod_timer(&priv->timer, exp);
	return 0;
}

static int virt_wdt_set_timeout(struct watchdog_device *wdd, unsigned int timeout)
{
	wdd->timeout = timeout;
	if (watchdog_active(wdd))
		return virt_wdt_ping(wdd);
	return 0;
}

static unsigned int virt_wdt_get_timeleft(struct watchdog_device *wdd)
{
	struct virt_wdt_priv *priv = watchdog_get_drvdata(wdd);
	unsigned long now = jiffies;
	unsigned long exp;

	if (!atomic_read(&priv->active))
		return 0;
	exp = READ_ONCE(priv->expires_jiffies);
	if (time_after_eq(now, exp))
		return 0;
	return jiffies_to_msecs(exp - now) / 1000U;
}

static const struct watchdog_info virt_wdt_info = {
	.options = WDIOF_SETTIMEOUT | WDIOF_KEEPALIVEPING | WDIOF_MAGICCLOSE,
	.identity = "MicroForge Virtual Watchdog",
};

static const struct watchdog_ops virt_wdt_ops = {
	.owner = THIS_MODULE,
	.start = virt_wdt_start,
	.stop = virt_wdt_stop,
	.ping = virt_wdt_ping,
	.set_timeout = virt_wdt_set_timeout,
	.get_timeleft = virt_wdt_get_timeleft,
};

/* Sysfs diagnostics & policy inspection */
static ssize_t policy_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct virt_wdt_priv *priv = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", policy_to_str(priv->policy));
}
static DEVICE_ATTR_RO(policy);

static ssize_t expired_count_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct virt_wdt_priv *priv = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lld\n", (long long)atomic64_read(&priv->timeout_count));
}
static DEVICE_ATTR_RO(expired_count);

static ssize_t ping_count_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct virt_wdt_priv *priv = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lld\n", (long long)atomic64_read(&priv->ping_count));
}
static DEVICE_ATTR_RO(ping_count);

static struct attribute *virt_wdt_attrs[] = {
	&dev_attr_policy.attr,
	&dev_attr_expired_count.attr,
	&dev_attr_ping_count.attr,
	NULL,
};
ATTRIBUTE_GROUPS(virt_wdt);

static void virt_wdt_timer_cleanup(void *data)
{
	struct virt_wdt_priv *priv = data;

	atomic_set(&priv->active, 0);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 2, 0)
	timer_delete_sync(&priv->timer);
#else
	del_timer_sync(&priv->timer);
#endif
	cancel_work_sync(&priv->notify_work);
}

static int virt_wdt_probe(struct platform_device *pdev)
{
	struct virt_wdt_priv *priv;
	struct device_node *np = pdev->dev.of_node;
	u32 min_to = 1, max_to = 120, default_to = 30;
	const char *pol_str = "event-only";
	int ret;

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = &pdev->dev;
	platform_set_drvdata(pdev, priv);

	of_property_read_u32(np, "microforge,min-timeout-sec", &min_to);
	of_property_read_u32(np, "microforge,max-timeout-sec", &max_to);
	of_property_read_u32(np, "timeout-sec", &default_to);
	of_property_read_string(np, "microforge,timeout-policy", &pol_str);

	if (mfwdt_validate_bounds(min_to, max_to)) {
		dev_err(&pdev->dev, "invalid DT timeout bounds min=%u max=%u\n",
			min_to, max_to);
		return -EINVAL;
	}

	if (policy_override && policy_override[0] != '\0')
		pol_str = policy_override;

	ret = parse_policy(pol_str, &priv->policy);
	if (ret) {
		dev_err(&pdev->dev, "invalid watchdog policy '%s'\n", pol_str);
		return ret;
	}

	INIT_WORK(&priv->notify_work, virt_wdt_notify_fn);
	timer_setup(&priv->timer, virt_wdt_timer_fn, 0);
	ret = devm_add_action_or_reset(&pdev->dev, virt_wdt_timer_cleanup, priv);
	if (ret)
		return ret;

	priv->wdd.info = &virt_wdt_info;
	priv->wdd.ops = &virt_wdt_ops;
	priv->wdd.min_timeout = min_to;
	priv->wdd.max_timeout = max_to;
	priv->wdd.timeout = mfwdt_clamp_default(default_to, min_to, max_to);
	priv->wdd.parent = &pdev->dev;

	watchdog_init_timeout(&priv->wdd, 0, &pdev->dev);
	watchdog_set_nowayout(&priv->wdd, nowayout);
	watchdog_set_drvdata(&priv->wdd, priv);
	watchdog_stop_on_unregister(&priv->wdd);

	ret = devm_watchdog_register_device(&pdev->dev, &priv->wdd);
	if (ret) {
		dev_err(&pdev->dev, "devm_watchdog_register_device failed: %d\n", ret);
		return ret;
	}

	dev_info(&pdev->dev,
		 "registered /dev/watchdog%d (timeout=%us [%u..%u], policy=%s, nowayout=%d)\n",
		 priv->wdd.id, priv->wdd.timeout, min_to, max_to,
		 policy_to_str(priv->policy), nowayout);
	return 0;
}

static void virt_wdt_remove_common(struct platform_device *pdev)
{
	dev_info(&pdev->dev, "removed virtual watchdog cleanly\n");
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0)
static void virt_wdt_remove(struct platform_device *pdev)
{
	virt_wdt_remove_common(pdev);
}
#else
static int virt_wdt_remove(struct platform_device *pdev)
{
	virt_wdt_remove_common(pdev);
	return 0;
}
#endif

static const struct of_device_id virt_wdt_of_match[] = {
	{ .compatible = "microforge,virt-wdt" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, virt_wdt_of_match);

static struct platform_driver virt_wdt_driver = {
	.probe = virt_wdt_probe,
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 11, 0) || LINUX_VERSION_CODE < KERNEL_VERSION(6, 3, 0)
	.remove = virt_wdt_remove,
#else
	.remove_new = virt_wdt_remove,
#endif
	.driver = {
		.name = DRV_NAME,
		.of_match_table = virt_wdt_of_match,
		.dev_groups = virt_wdt_groups,
	},
};
module_platform_driver(virt_wdt_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("MicroForge Linux Contributors");
MODULE_DESCRIPTION("MicroForge software-simulated virtual watchdog platform driver");
