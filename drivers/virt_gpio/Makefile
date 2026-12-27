# SPDX-License-Identifier: GPL-2.0-only
obj-m += virt_gpio.o
ccflags-y += -Wall -Werror

ifdef KUNIT_BUILD
obj-m += virt_gpio_kunit.o
endif

all:
	$(MAKE) -C $(KERNELDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KERNELDIR) M=$(PWD) clean
