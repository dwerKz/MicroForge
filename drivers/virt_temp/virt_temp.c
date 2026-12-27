// SPDX-License-Identifier: GPL-2.0-only
/*
 * MicroForge virtual temperature sensor: /dev/mftemp0, hwmon and sysfs.
 *
 * There is no hardware behind this node. A delayed work item produces an
 * integer waveform, or returns the value injected from userspace.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/poll.h>
#include <linux/wait.h>
#include <linux/mutex.h>
#include <linux/workqueue.h>
#include <linux/hwmon.h>
#include <linux/ktime.h>
#include <linux/string.h>
#include <linux/version.h>
#include <linux/slab.h>
#include <linux/limits.h>

#include "virt_temp_core.h"

#define DRV_NAME	"microforge_virt_temp"
#define DEV_NAME	"mftemp0"

struct virt_temp_priv {
	struct device *dev;
	struct cdev cdev;
	struct class *cls;
	struct device *chrdev;
	dev_t devt;
	struct device *hwmon_dev;

	struct mutex lock;
	wait_queue_head_t waitq;
	struct delayed_work sample_work;
	bool shutting_down;

	/* Configuration */
	u32 sampling_interval_ms;
	u32 mode;
	s32 base_temp_mc;
	s32 min_mc;
	s32 warn_mc;
	s32 crit_mc;

	/* Injection override */
	bool inject_active;
	s32 inject_temp_mc;

	/* Live reading & statistics */
	u64 seq;
	u64 tick;
	u64 total_samples;
	u64 alarm_events;
	ktime_t last_ts;
	s32 current_temp_mc;
	s32 last_min_mc;
	s32 last_max_mc;
	u32 alarm_flags;
};

struct virt_temp_fh {
	struct virt_temp_priv *priv;
	u64 last_seq_seen;
};

static const char *mode_to_str(u32 mode)
{
	switch (mode) {
	case MFTEMP_MODE_STATIC:
		return "static";
	case MFTEMP_MODE_SINE:
		return "sine";
	case MFTEMP_MODE_RAMP:
		return "ramp";
	default:
		return "unknown";
	}
}

static int str_to_mode(const char *s, u32 *out)
{
	if (sysfs_streq(s, "static")) {
		*out = MFTEMP_MODE_STATIC;
		return 0;
	}
	if (sysfs_streq(s, "sine")) {
		*out = MFTEMP_MODE_SINE;
		return 0;
	}
	if (sysfs_streq(s, "ramp")) {
		*out = MFTEMP_MODE_RAMP;
		return 0;
	}
	return -EINVAL;
}

static void virt_temp_update_locked(struct virt_temp_priv *priv)
{
	s32 val;
	u32 new_alarm;

	if (priv->inject_active)
		val = priv->inject_temp_mc;
	else
		val = mftemp_compute_wave_mc(priv->mode, priv->base_temp_mc, priv->tick++);

	new_alarm = mftemp_eval_alarm(val, priv->min_mc, priv->warn_mc, priv->crit_mc);

	priv->current_temp_mc = val;
	priv->last_ts = ktime_get_real();
	priv->seq++;
	priv->total_samples++;
	priv->alarm_flags = new_alarm;

	if (priv->total_samples == 1) {
		priv->last_min_mc = val;
		priv->last_max_mc = val;
	} else {
		if (val < priv->last_min_mc)
			priv->last_min_mc = val;
		if (val > priv->last_max_mc)
			priv->last_max_mc = val;
	}

	if (new_alarm != MFTEMP_ALARM_NONE)
		priv->alarm_events++;

	wake_up_interruptible(&priv->waitq);
}

static void virt_temp_work_fn(struct work_struct *work)
{
	struct virt_temp_priv *priv =
		container_of(to_delayed_work(work), struct virt_temp_priv, sample_work);
	u32 delay_ms;

	mutex_lock(&priv->lock);
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return;
	}
	virt_temp_update_locked(priv);
	delay_ms = priv->sampling_interval_ms;
	if (!priv->shutting_down)
		schedule_delayed_work(&priv->sample_work, msecs_to_jiffies(delay_ms));
	mutex_unlock(&priv->lock);
}

/* ========================= Character Device Ops ========================= */
static int virt_temp_open(struct inode *inode, struct file *file)
{
	struct virt_temp_priv *priv =
		container_of(inode->i_cdev, struct virt_temp_priv, cdev);
	struct virt_temp_fh *fh;

	fh = kzalloc(sizeof(*fh), GFP_KERNEL);
	if (!fh)
		return -ENOMEM;

	fh->priv = priv;
	fh->last_seq_seen = 0;
	file->private_data = fh;
	return nonseekable_open(inode, file);
}

static int virt_temp_release(struct inode *inode, struct file *file)
{
	kfree(file->private_data);
	file->private_data = NULL;
	return 0;
}

static ssize_t virt_temp_read(struct file *file, char __user *buf,
			      size_t count, loff_t *ppos)
{
	struct virt_temp_fh *fh = file->private_data;
	struct virt_temp_priv *priv = fh->priv;
	char kbuf[128];
	u64 seq;
	int len;

	if (*ppos > 0)
		return 0;

	if (mutex_lock_interruptible(&priv->lock))
		return -ERESTARTSYS;
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return -ENODEV;
	}

	seq = priv->seq;
	len = scnprintf(kbuf, sizeof(kbuf),
			"temp_mc=%d seq=%llu ts_ns=%lld alarm=0x%x\n",
			priv->current_temp_mc,
			(unsigned long long)seq,
			(long long)ktime_to_ns(priv->last_ts),
			priv->alarm_flags);
	mutex_unlock(&priv->lock);

	if (count < (size_t)len)
		return -EINVAL;
	if (copy_to_user(buf, kbuf, len))
		return -EFAULT;

	mutex_lock(&priv->lock);
	if (seq > fh->last_seq_seen)
		fh->last_seq_seen = seq;
	mutex_unlock(&priv->lock);

	*ppos += len;
	return len;
}

static ssize_t virt_temp_write(struct file *file, const char __user *buf,
			       size_t count, loff_t *ppos)
{
	struct virt_temp_fh *fh = file->private_data;
	struct virt_temp_priv *priv = fh->priv;
	char kbuf[64];
	char *trimmed, *eq;
	int ret = 0;

	if (count == 0)
		return -EINVAL;
	if (count >= sizeof(kbuf))
		return -EMSGSIZE;
	if (copy_from_user(kbuf, buf, count))
		return -EFAULT;
	kbuf[count] = '\0';
	trimmed = strim(kbuf);

	eq = strchr(trimmed, '=');
	if (!eq)
		return -EINVAL;
	*eq++ = '\0';

	if (mutex_lock_interruptible(&priv->lock))
		return -ERESTARTSYS;
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return -ENODEV;
	}

	if (strcmp(trimmed, "interval") == 0) {
		u32 val;

		ret = kstrtou32(eq, 10, &val);
		if (!ret)
			ret = mftemp_validate_interval_ms(val);
		if (!ret) {
			priv->sampling_interval_ms = val;
			mod_delayed_work(system_wq, &priv->sample_work,
					 msecs_to_jiffies(val));
		}
	} else if (strcmp(trimmed, "inject") == 0) {
		if (strcmp(eq, "clear") == 0) {
			priv->inject_active = false;
		} else {
			s32 val;

			ret = kstrtos32(eq, 10, &val);
			if (!ret)
				ret = mftemp_validate_temp_mc(val);
			if (!ret) {
				priv->inject_active = true;
				priv->inject_temp_mc = val;
				virt_temp_update_locked(priv);
			}
		}
	} else if (strcmp(trimmed, "mode") == 0) {
		u32 mode;

		ret = str_to_mode(eq, &mode);
		if (!ret) {
			priv->mode = mode;
			priv->inject_active = false;
		}
	} else {
		ret = -EINVAL;
	}

	mutex_unlock(&priv->lock);
	return ret ? ret : (ssize_t)count;
}

static __poll_t virt_temp_poll(struct file *file, poll_table *wait)
{
	struct virt_temp_fh *fh = file->private_data;
	struct virt_temp_priv *priv = fh->priv;
	__poll_t mask = 0;

	poll_wait(file, &priv->waitq, wait);
	mutex_lock(&priv->lock);
	if (priv->shutting_down)
		mask |= EPOLLHUP | EPOLLERR;
	else if (priv->seq != fh->last_seq_seen)
		mask |= EPOLLIN | EPOLLRDNORM;
	mutex_unlock(&priv->lock);
	return mask;
}

static long virt_temp_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct virt_temp_fh *fh = file->private_data;
	struct virt_temp_priv *priv = fh->priv;
	void __user *uarg = (void __user *)arg;
	int ret = 0;

	if (_IOC_TYPE(cmd) != MFTEMP_IOC_MAGIC)
		return -ENOTTY;

	switch (cmd) {
	case MFTEMP_IOC_GET_SAMPLE: {
		struct mftemp_sample s = { 0 };

		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		s.timestamp_ns = (u64)ktime_to_ns(priv->last_ts);
		s.seq = priv->seq;
		s.temp_mc = priv->current_temp_mc;
		s.alarm_flags = priv->alarm_flags;
		mutex_unlock(&priv->lock);

		if (copy_to_user(uarg, &s, sizeof(s)))
			return -EFAULT;

		mutex_lock(&priv->lock);
		if (s.seq > fh->last_seq_seen)
			fh->last_seq_seen = s.seq;
		mutex_unlock(&priv->lock);
		break;
	}
	case MFTEMP_IOC_GET_CONFIG: {
		struct mftemp_config cfg = { 0 };

		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		cfg.api_version = MFTEMP_API_VERSION;
		cfg.sampling_interval_ms = priv->sampling_interval_ms;
		cfg.mode = priv->mode;
		cfg.min_mc = priv->min_mc;
		cfg.warn_mc = priv->warn_mc;
		cfg.crit_mc = priv->crit_mc;
		mutex_unlock(&priv->lock);

		if (copy_to_user(uarg, &cfg, sizeof(cfg)))
			return -EFAULT;
		break;
	}
	case MFTEMP_IOC_SET_CONFIG: {
		struct mftemp_config cfg;

		if (copy_from_user(&cfg, uarg, sizeof(cfg)))
			return -EFAULT;
		if (cfg.api_version != MFTEMP_API_VERSION)
			return -EINVAL;
		if (cfg.mode > MFTEMP_MODE_RAMP)
			return -EINVAL;
		ret = mftemp_validate_interval_ms(cfg.sampling_interval_ms);
		if (ret)
			return ret;
		ret = mftemp_validate_thresholds(cfg.min_mc, cfg.warn_mc, cfg.crit_mc);
		if (ret)
			return ret;

		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		priv->sampling_interval_ms = cfg.sampling_interval_ms;
		priv->mode = cfg.mode;
		priv->min_mc = cfg.min_mc;
		priv->warn_mc = cfg.warn_mc;
		priv->crit_mc = cfg.crit_mc;
		priv->alarm_flags = mftemp_eval_alarm(priv->current_temp_mc,
						      priv->min_mc, priv->warn_mc, priv->crit_mc);
		mod_delayed_work(system_wq, &priv->sample_work,
				 msecs_to_jiffies(priv->sampling_interval_ms));
		mutex_unlock(&priv->lock);
		break;
	}
	case MFTEMP_IOC_INJECT_TEMP: {
		s32 temp_mc;

		if (copy_from_user(&temp_mc, uarg, sizeof(temp_mc)))
			return -EFAULT;
		ret = mftemp_validate_temp_mc(temp_mc);
		if (ret)
			return ret;

		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		priv->inject_active = true;
		priv->inject_temp_mc = temp_mc;
		virt_temp_update_locked(priv);
		mutex_unlock(&priv->lock);
		break;
	}
	case MFTEMP_IOC_GET_STATS: {
		struct mftemp_stats st = { 0 };

		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		st.total_samples = priv->total_samples;
		st.alarm_events = priv->alarm_events;
		st.last_min_mc = priv->last_min_mc;
		st.last_max_mc = priv->last_max_mc;
		st.current_temp_mc = priv->current_temp_mc;
		st.active_mode = priv->mode;
		mutex_unlock(&priv->lock);

		if (copy_to_user(uarg, &st, sizeof(st)))
			return -EFAULT;
		break;
	}
	case MFTEMP_IOC_RESET_STATS:
		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		priv->total_samples = 0;
		priv->alarm_events = 0;
		priv->last_min_mc = priv->current_temp_mc;
		priv->last_max_mc = priv->current_temp_mc;
		mutex_unlock(&priv->lock);
		break;
	default:
		return -ENOTTY;
	}

	return 0;
}

static const struct file_operations virt_temp_fops = {
	.owner = THIS_MODULE,
	.open = virt_temp_open,
	.release = virt_temp_release,
	.read = virt_temp_read,
	.write = virt_temp_write,
	.poll = virt_temp_poll,
	.unlocked_ioctl = virt_temp_ioctl,
};

/* ========================= HWMON Interface ========================= */
static umode_t virt_temp_hwmon_is_visible(const void *data,
					  enum hwmon_sensor_types type,
					  u32 attr, int channel)
{
	if (type == hwmon_chip && attr == hwmon_chip_update_interval)
		return 0644;
	if (type != hwmon_temp || channel != 0)
		return 0;
	switch (attr) {
	case hwmon_temp_input:
	case hwmon_temp_min:
	case hwmon_temp_max:
	case hwmon_temp_crit:
	case hwmon_temp_max_alarm:
	case hwmon_temp_crit_alarm:
	case hwmon_temp_label:
		return 0444;
	default:
		return 0;
	}
}

static int virt_temp_hwmon_read(struct device *dev, enum hwmon_sensor_types type,
				u32 attr, int channel, long *val)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);

	mutex_lock(&priv->lock);
	if (type == hwmon_chip && attr == hwmon_chip_update_interval) {
		*val = priv->sampling_interval_ms;
		mutex_unlock(&priv->lock);
		return 0;
	}
	if (type == hwmon_temp) {
		switch (attr) {
		case hwmon_temp_input:
			*val = priv->current_temp_mc;
			break;
		case hwmon_temp_min:
			*val = priv->min_mc;
			break;
		case hwmon_temp_max:
			*val = priv->warn_mc;
			break;
		case hwmon_temp_crit:
			*val = priv->crit_mc;
			break;
		case hwmon_temp_max_alarm:
			*val = !!(priv->alarm_flags & MFTEMP_ALARM_WARN);
			break;
		case hwmon_temp_crit_alarm:
			*val = !!(priv->alarm_flags & MFTEMP_ALARM_CRIT);
			break;
		default:
			mutex_unlock(&priv->lock);
			return -EOPNOTSUPP;
		}
		mutex_unlock(&priv->lock);
		return 0;
	}
	mutex_unlock(&priv->lock);
	return -EOPNOTSUPP;
}

static int virt_temp_hwmon_write(struct device *dev, enum hwmon_sensor_types type,
				 u32 attr, int channel, long val)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	int ret;

	if (type != hwmon_chip || attr != hwmon_chip_update_interval)
		return -EOPNOTSUPP;
	if (val < 0 || val > U32_MAX)
		return -ERANGE;
	ret = mftemp_validate_interval_ms((u32)val);
	if (ret)
		return ret;

	mutex_lock(&priv->lock);
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return -ENODEV;
	}
	priv->sampling_interval_ms = (u32)val;
	mod_delayed_work(system_wq, &priv->sample_work,
			 msecs_to_jiffies(priv->sampling_interval_ms));
	mutex_unlock(&priv->lock);
	return 0;
}

static int virt_temp_hwmon_read_string(struct device *dev,
				       enum hwmon_sensor_types type,
				       u32 attr, int channel, const char **str)
{
	if (type == hwmon_temp && attr == hwmon_temp_label && channel == 0) {
		*str = "MicroForge Virtual Die";
		return 0;
	}
	return -EOPNOTSUPP;
}

static const struct hwmon_channel_info *const virt_temp_hwmon_info[] = {
	HWMON_CHANNEL_INFO(chip, HWMON_C_UPDATE_INTERVAL),
	HWMON_CHANNEL_INFO(temp,
			   HWMON_T_INPUT | HWMON_T_MIN | HWMON_T_MAX |
			   HWMON_T_CRIT | HWMON_T_MAX_ALARM |
			   HWMON_T_CRIT_ALARM | HWMON_T_LABEL),
	NULL
};

static const struct hwmon_ops virt_temp_hwmon_ops = {
	.is_visible = virt_temp_hwmon_is_visible,
	.read = virt_temp_hwmon_read,
	.write = virt_temp_hwmon_write,
	.read_string = virt_temp_hwmon_read_string,
};

static const struct hwmon_chip_info virt_temp_chip_info = {
	.ops = &virt_temp_hwmon_ops,
	.info = virt_temp_hwmon_info,
};

/* ========================= Extra Sysfs Attributes ========================= */
static ssize_t sampling_interval_ms_show(struct device *dev,
					 struct device_attribute *attr, char *buf)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	u32 val;

	mutex_lock(&priv->lock);
	val = priv->sampling_interval_ms;
	mutex_unlock(&priv->lock);
	return sysfs_emit(buf, "%u\n", val);
}

static ssize_t sampling_interval_ms_store(struct device *dev,
					  struct device_attribute *attr,
					  const char *buf, size_t count)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	u32 val;
	int ret;

	ret = kstrtou32(buf, 10, &val);
	if (ret)
		return ret;
	ret = mftemp_validate_interval_ms(val);
	if (ret)
		return ret;

	mutex_lock(&priv->lock);
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return -ENODEV;
	}
	priv->sampling_interval_ms = val;
	mod_delayed_work(system_wq, &priv->sample_work, msecs_to_jiffies(val));
	mutex_unlock(&priv->lock);
	return count;
}
static DEVICE_ATTR_RW(sampling_interval_ms);

static ssize_t mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	u32 mode;

	mutex_lock(&priv->lock);
	mode = priv->mode;
	mutex_unlock(&priv->lock);
	return sysfs_emit(buf, "%s\n", mode_to_str(mode));
}

static ssize_t mode_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	u32 mode;

	if (str_to_mode(buf, &mode))
		return -EINVAL;

	mutex_lock(&priv->lock);
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return -ENODEV;
	}
	priv->mode = mode;
	priv->inject_active = false;
	mutex_unlock(&priv->lock);
	return count;
}
static DEVICE_ATTR_RW(mode);

static ssize_t inject_temp_mc_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	s32 val;
	int ret;

	if (sysfs_streq(buf, "clear")) {
		mutex_lock(&priv->lock);
		if (priv->shutting_down) {
			mutex_unlock(&priv->lock);
			return -ENODEV;
		}
		priv->inject_active = false;
		mutex_unlock(&priv->lock);
		return count;
	}
	ret = kstrtos32(buf, 10, &val);
	if (ret)
		return ret;
	ret = mftemp_validate_temp_mc(val);
	if (ret)
		return ret;

	mutex_lock(&priv->lock);
	if (priv->shutting_down) {
		mutex_unlock(&priv->lock);
		return -ENODEV;
	}
	priv->inject_active = true;
	priv->inject_temp_mc = val;
	virt_temp_update_locked(priv);
	mutex_unlock(&priv->lock);
	return count;
}
static DEVICE_ATTR_WO(inject_temp_mc);

static ssize_t sample_count_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct virt_temp_priv *priv = dev_get_drvdata(dev);
	u64 cnt;

	mutex_lock(&priv->lock);
	cnt = priv->total_samples;
	mutex_unlock(&priv->lock);
	return sysfs_emit(buf, "%llu\n", (unsigned long long)cnt);
}
static DEVICE_ATTR_RO(sample_count);

static struct attribute *virt_temp_attrs[] = {
	&dev_attr_sampling_interval_ms.attr,
	&dev_attr_mode.attr,
	&dev_attr_inject_temp_mc.attr,
	&dev_attr_sample_count.attr,
	NULL,
};
ATTRIBUTE_GROUPS(virt_temp);

/* ========================= Platform Probe / Remove ========================= */
static int virt_temp_parse_dt(struct virt_temp_priv *priv, struct device_node *np)
{
	u32 interval = 1000;
	s32 base = 25000, min_t = -40000, warn_t = 65000, crit_t = 85000;
	const char *mode_str = "sine";
	u32 mode = MFTEMP_MODE_SINE;
	int ret;

	of_property_read_u32(np, "microforge,sampling-interval-ms", &interval);
	of_property_read_s32(np, "microforge,default-temp-mc", &base);
	of_property_read_s32(np, "microforge,min-mc", &min_t);
	of_property_read_s32(np, "microforge,warn-mc", &warn_t);
	of_property_read_s32(np, "microforge,crit-mc", &crit_t);
	of_property_read_string(np, "microforge,mode", &mode_str);

	ret = mftemp_validate_interval_ms(interval);
	if (ret) {
		dev_err(priv->dev, "invalid DT sampling-interval-ms: %u\n", interval);
		return ret;
	}
	ret = mftemp_validate_temp_mc(base);
	if (ret) {
		dev_err(priv->dev, "invalid DT default-temp-mc: %d\n", base);
		return ret;
	}
	ret = mftemp_validate_thresholds(min_t, warn_t, crit_t);
	if (ret) {
		dev_err(priv->dev, "invalid DT thresholds min=%d warn=%d crit=%d\n",
			min_t, warn_t, crit_t);
		return ret;
	}
	ret = str_to_mode(mode_str, &mode);
	if (ret) {
		dev_err(priv->dev, "invalid DT mode: %s\n", mode_str);
		return ret;
	}

	priv->sampling_interval_ms = interval;
	priv->base_temp_mc = base;
	priv->min_mc = min_t;
	priv->warn_mc = warn_t;
	priv->crit_mc = crit_t;
	priv->mode = mode;
	return 0;
}

static int virt_temp_probe(struct platform_device *pdev)
{
	struct virt_temp_priv *priv;
	int ret;

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = &pdev->dev;
	mutex_init(&priv->lock);
	init_waitqueue_head(&priv->waitq);
	INIT_DELAYED_WORK(&priv->sample_work, virt_temp_work_fn);
	platform_set_drvdata(pdev, priv);

	ret = virt_temp_parse_dt(priv, pdev->dev.of_node);
	if (ret)
		return ret;

	ret = alloc_chrdev_region(&priv->devt, 0, 1, DEV_NAME);
	if (ret)
		return ret;

	cdev_init(&priv->cdev, &virt_temp_fops);
	priv->cdev.owner = THIS_MODULE;
	ret = cdev_add(&priv->cdev, priv->devt, 1);
	if (ret)
		goto err_unreg_chrdev;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	priv->cls = class_create("microforge_temp");
#else
	priv->cls = class_create(THIS_MODULE, "microforge_temp");
#endif
	if (IS_ERR(priv->cls)) {
		ret = PTR_ERR(priv->cls);
		goto err_cdev_del;
	}

	priv->chrdev = device_create_with_groups(priv->cls, &pdev->dev, priv->devt,
						 priv, virt_temp_groups, DEV_NAME);
	if (IS_ERR(priv->chrdev)) {
		ret = PTR_ERR(priv->chrdev);
		goto err_class_destroy;
	}

	priv->hwmon_dev = hwmon_device_register_with_info(&pdev->dev, "virt_temp",
							priv, &virt_temp_chip_info, NULL);
	if (IS_ERR(priv->hwmon_dev)) {
		ret = PTR_ERR(priv->hwmon_dev);
		goto err_device_destroy;
	}

	mutex_lock(&priv->lock);
	virt_temp_update_locked(priv);
	mutex_unlock(&priv->lock);
	schedule_delayed_work(&priv->sample_work,
			      msecs_to_jiffies(priv->sampling_interval_ms));

	dev_info(&pdev->dev,
		 "probed /dev/%s (interval=%ums, mode=%s, warn=%dmC, crit=%dmC)\n",
		 DEV_NAME, priv->sampling_interval_ms, mode_to_str(priv->mode),
		 priv->warn_mc, priv->crit_mc);
	return 0;

err_device_destroy:
	device_destroy(priv->cls, priv->devt);
err_class_destroy:
	class_destroy(priv->cls);
err_cdev_del:
	cdev_del(&priv->cdev);
err_unreg_chrdev:
	unregister_chrdev_region(priv->devt, 1);
	return ret;
}

static void virt_temp_remove_common(struct platform_device *pdev)
{
	struct virt_temp_priv *priv = platform_get_drvdata(pdev);

	mutex_lock(&priv->lock);
	priv->shutting_down = true;
	wake_up_interruptible_all(&priv->waitq);
	mutex_unlock(&priv->lock);

	cancel_delayed_work_sync(&priv->sample_work);
	hwmon_device_unregister(priv->hwmon_dev);
	device_destroy(priv->cls, priv->devt);
	class_destroy(priv->cls);
	cdev_del(&priv->cdev);
	unregister_chrdev_region(priv->devt, 1);
	dev_info(&pdev->dev, "removed virtual temp sensor cleanly\n");
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0)
static void virt_temp_remove(struct platform_device *pdev)
{
	virt_temp_remove_common(pdev);
}
#else
static int virt_temp_remove(struct platform_device *pdev)
{
	virt_temp_remove_common(pdev);
	return 0;
}
#endif

static const struct of_device_id virt_temp_of_match[] = {
	{ .compatible = "microforge,virt-temp" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, virt_temp_of_match);

static struct platform_driver virt_temp_driver = {
	.probe = virt_temp_probe,
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 11, 0) || LINUX_VERSION_CODE < KERNEL_VERSION(6, 3, 0)
	.remove = virt_temp_remove,
#else
	.remove_new = virt_temp_remove,
#endif
	.driver = {
		.name = DRV_NAME,
		.of_match_table = virt_temp_of_match,
		/* open file handles point into devm memory: forbid sysfs unbind */
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(virt_temp_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("MicroForge Linux Contributors");
MODULE_DESCRIPTION("MicroForge software-simulated virtual temperature sensor (cdev + hwmon)");
