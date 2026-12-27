// SPDX-License-Identifier: GPL-2.0-only
/*
 * MicroForge virtual GPIO controller (gpiolib + irq_sim).
 *
 * There are no physical pins. External signals on input lines are simulated
 * through the 'pin_stimulus' sysfs file ("<pin>=<0|1>").
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/gpio/driver.h>
#include <linux/spinlock.h>
#include <linux/bitmap.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/version.h>
#include <linux/irq_sim.h>

#ifndef CONFIG_IRQ_SIM
#error "virt_gpio needs CONFIG_IRQ_SIM (enable CONFIG_GPIO_SIM)"
#endif

#include "virt_gpio_core.h"

#define DRV_NAME		"microforge_virt_gpio"

struct virt_gpio_priv {
	struct device *dev;
	struct gpio_chip gc;
	spinlock_t lock;
	unsigned long dir_in_mask;	/* 1 = input, 0 = output */
	unsigned long value_mask;	/* current logic state */
	u32 ngpios;
	const char *label;
	struct irq_domain *irq_domain;
};

static int virt_gpio_check_offset(struct virt_gpio_priv *priv, unsigned int offset)
{
	return (offset < priv->ngpios) ? 0 : -EINVAL;
}

static void virt_gpio_maybe_fire_irq(struct virt_gpio_priv *priv,
				     unsigned int offset, int old_val, int new_val)
{
	int virq;
	unsigned int trig;

	if (!priv->irq_domain || old_val == new_val)
		return;

	virq = irq_find_mapping(priv->irq_domain, offset);
	if (virq <= 0)
		return;

	trig = irq_get_trigger_type(virq);
	if ((new_val && !old_val && (trig & IRQ_TYPE_EDGE_RISING)) ||
	    (!new_val && old_val && (trig & IRQ_TYPE_EDGE_FALLING))) {
		irq_set_irqchip_state(virq, IRQCHIP_STATE_PENDING, true);
	}
}

static int virt_gpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct virt_gpio_priv *priv = gpiochip_get_data(gc);
	unsigned long flags;
	int is_in;

	if (virt_gpio_check_offset(priv, offset))
		return -EINVAL;

	spin_lock_irqsave(&priv->lock, flags);
	is_in = test_bit(offset, &priv->dir_in_mask);
	spin_unlock_irqrestore(&priv->lock, flags);

	return is_in ? GPIO_LINE_DIRECTION_IN : GPIO_LINE_DIRECTION_OUT;
}

static int virt_gpio_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct virt_gpio_priv *priv = gpiochip_get_data(gc);
	unsigned long flags;

	if (virt_gpio_check_offset(priv, offset))
		return -EINVAL;

	spin_lock_irqsave(&priv->lock, flags);
	set_bit(offset, &priv->dir_in_mask);
	spin_unlock_irqrestore(&priv->lock, flags);
	return 0;
}

static int virt_gpio_direction_output(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct virt_gpio_priv *priv = gpiochip_get_data(gc);
	unsigned long flags;
	int old_val, new_val = !!value;

	if (virt_gpio_check_offset(priv, offset))
		return -EINVAL;

	spin_lock_irqsave(&priv->lock, flags);
	old_val = test_bit(offset, &priv->value_mask);
	clear_bit(offset, &priv->dir_in_mask);
	if (new_val)
		set_bit(offset, &priv->value_mask);
	else
		clear_bit(offset, &priv->value_mask);
	spin_unlock_irqrestore(&priv->lock, flags);

	virt_gpio_maybe_fire_irq(priv, offset, old_val, new_val);
	return 0;
}

static int virt_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct virt_gpio_priv *priv = gpiochip_get_data(gc);
	unsigned long flags;
	int val;

	if (virt_gpio_check_offset(priv, offset))
		return -EINVAL;

	spin_lock_irqsave(&priv->lock, flags);
	val = test_bit(offset, &priv->value_mask) ? 1 : 0;
	spin_unlock_irqrestore(&priv->lock, flags);
	return val;
}

static void virt_gpio_set(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct virt_gpio_priv *priv = gpiochip_get_data(gc);
	unsigned long flags;
	int old_val, new_val = !!value;

	if (virt_gpio_check_offset(priv, offset))
		return;

	spin_lock_irqsave(&priv->lock, flags);
	if (test_bit(offset, &priv->dir_in_mask)) {
		spin_unlock_irqrestore(&priv->lock, flags);
		return;
	}
	old_val = test_bit(offset, &priv->value_mask);
	if (new_val)
		set_bit(offset, &priv->value_mask);
	else
		clear_bit(offset, &priv->value_mask);
	spin_unlock_irqrestore(&priv->lock, flags);

	virt_gpio_maybe_fire_irq(priv, offset, old_val, new_val);
}

static int virt_gpio_to_irq(struct gpio_chip *gc, unsigned int offset)
{
	struct virt_gpio_priv *priv = gpiochip_get_data(gc);
	int virq;

	if (virt_gpio_check_offset(priv, offset))
		return -EINVAL;
	if (!priv->irq_domain)
		return -ENXIO;

	virq = irq_create_mapping(priv->irq_domain, offset);
	return virq ? virq : -ENXIO;
}

/* Sysfs stimulus: echo "0=1" > /sys/bus/platform/devices/.../pin_stimulus */
static ssize_t pin_stimulus_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct virt_gpio_priv *priv = dev_get_drvdata(dev);
	char kbuf[32];
	char *trimmed, *eq;
	u32 pin, level;
	unsigned long flags;
	int old_val, ret;

	if (count == 0 || count >= sizeof(kbuf))
		return -EINVAL;
	memcpy(kbuf, buf, count);
	kbuf[count] = '\0';
	trimmed = strim(kbuf);

	eq = strchr(trimmed, '=');
	if (!eq)
		return -EINVAL;
	*eq++ = '\0';

	ret = kstrtou32(trimmed, 10, &pin);
	if (ret || pin >= priv->ngpios)
		return -EINVAL;
	ret = kstrtou32(eq, 10, &level);
	if (ret || level > 1)
		return -EINVAL;

	spin_lock_irqsave(&priv->lock, flags);
	if (!test_bit(pin, &priv->dir_in_mask)) {
		spin_unlock_irqrestore(&priv->lock, flags);
		return -EPERM; /* only drive input pins via external stimulus */
	}
	old_val = test_bit(pin, &priv->value_mask);
	if (level)
		set_bit(pin, &priv->value_mask);
	else
		clear_bit(pin, &priv->value_mask);
	spin_unlock_irqrestore(&priv->lock, flags);

	virt_gpio_maybe_fire_irq(priv, pin, old_val, (int)level);
	return count;
}
static DEVICE_ATTR_WO(pin_stimulus);

static ssize_t state_snapshot_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct virt_gpio_priv *priv = dev_get_drvdata(dev);
	unsigned long flags, dir_in, vals;

	spin_lock_irqsave(&priv->lock, flags);
	dir_in = priv->dir_in_mask;
	vals = priv->value_mask;
	spin_unlock_irqrestore(&priv->lock, flags);

	return sysfs_emit(buf, "ngpios=%u dir_in=0x%lx values=0x%lx\n",
			  priv->ngpios, dir_in, vals);
}
static DEVICE_ATTR_RO(state_snapshot);

static struct attribute *virt_gpio_attrs[] = {
	&dev_attr_pin_stimulus.attr,
	&dev_attr_state_snapshot.attr,
	NULL,
};
ATTRIBUTE_GROUPS(virt_gpio);

static int virt_gpio_probe(struct platform_device *pdev)
{
	struct virt_gpio_priv *priv;
	struct device_node *np = pdev->dev.of_node;
	u32 ngpios = MF_DEFAULT_GPIOS;
	u32 in_mask = 0x0f;
	u32 out_mask = 0x00;
	const char *label = "microforge-virt-gpio";
	int ret;

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = &pdev->dev;
	spin_lock_init(&priv->lock);
	platform_set_drvdata(pdev, priv);

	of_property_read_u32(np, "ngpios", &ngpios);
	if (mfgpio_validate_ngpios(ngpios)) {
		dev_err(&pdev->dev, "invalid DT ngpios=%u (valid 1..%u)\n",
			ngpios, MF_MAX_GPIOS);
		return -EINVAL;
	}
	of_property_read_string(np, "microforge,label", &label);
	of_property_read_u32(np, "microforge,input-mask", &in_mask);
	of_property_read_u32(np, "microforge,initial-out-mask", &out_mask);

	priv->ngpios = ngpios;
	priv->label = label;
	priv->dir_in_mask = in_mask & mfgpio_pin_mask(ngpios);
	priv->value_mask = out_mask & ~priv->dir_in_mask & mfgpio_pin_mask(ngpios);

	priv->irq_domain = devm_irq_domain_create_sim(&pdev->dev,
						      dev_fwnode(&pdev->dev),
						      priv->ngpios);
	if (IS_ERR(priv->irq_domain)) {
		dev_err(&pdev->dev, "failed to create irq_sim domain\n");
		return PTR_ERR(priv->irq_domain);
	}

	priv->gc.label = priv->label;
	priv->gc.parent = &pdev->dev;
	priv->gc.owner = THIS_MODULE;
	priv->gc.base = -1;
	priv->gc.ngpio = (u16)priv->ngpios;
	priv->gc.get_direction = virt_gpio_get_direction;
	priv->gc.direction_input = virt_gpio_direction_input;
	priv->gc.direction_output = virt_gpio_direction_output;
	priv->gc.get = virt_gpio_get;
	priv->gc.set = virt_gpio_set;
	priv->gc.to_irq = virt_gpio_to_irq;
	priv->gc.can_sleep = false;

	ret = devm_gpiochip_add_data(&pdev->dev, &priv->gc, priv);
	if (ret) {
		dev_err(&pdev->dev, "devm_gpiochip_add_data failed: %d\n", ret);
		return ret;
	}

	dev_info(&pdev->dev,
		 "registered gpiochip label='%s' ngpios=%u base=%d dir_in=0x%lx\n",
		 priv->label, priv->ngpios, priv->gc.base, priv->dir_in_mask);
	return 0;
}

static void virt_gpio_remove_common(struct platform_device *pdev)
{
	dev_info(&pdev->dev, "removed virtual gpio controller cleanly\n");
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0)
static void virt_gpio_remove(struct platform_device *pdev)
{
	virt_gpio_remove_common(pdev);
}
#else
static int virt_gpio_remove(struct platform_device *pdev)
{
	virt_gpio_remove_common(pdev);
	return 0;
}
#endif

static const struct of_device_id virt_gpio_of_match[] = {
	{ .compatible = "microforge,virt-gpio" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, virt_gpio_of_match);

static struct platform_driver virt_gpio_driver = {
	.probe = virt_gpio_probe,
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 11, 0) || LINUX_VERSION_CODE < KERNEL_VERSION(6, 3, 0)
	.remove = virt_gpio_remove,
#else
	.remove_new = virt_gpio_remove,
#endif
	.driver = {
		.name = DRV_NAME,
		.of_match_table = virt_gpio_of_match,
		.dev_groups = virt_gpio_groups,
		/* unbinding with requested lines frees the IRQ domain under them (oops) */
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(virt_gpio_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("MicroForge Linux Contributors");
MODULE_DESCRIPTION("MicroForge software-simulated virtual GPIO controller with irq_sim");
