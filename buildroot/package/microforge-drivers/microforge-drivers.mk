################################################################################
#
# microforge-drivers
#
################################################################################

MICROFORGE_DRIVERS_VERSION = 1.0.0
MICROFORGE_DRIVERS_SITE = $(BR2_EXTERNAL_MICROFORGE_PATH)/../drivers
MICROFORGE_DRIVERS_SITE_METHOD = local
MICROFORGE_DRIVERS_LICENSE = GPL-2.0-only
MICROFORGE_DRIVERS_INSTALL_STAGING = YES
MICROFORGE_DRIVERS_MODULE_SUBDIRS = virt_temp virt_gpio virt_wdt
# set by scripts/build.sh --kunit
MICROFORGE_DRIVERS_MODULE_MAKE_OPTS = $(if $(MICROFORGE_KUNIT),KUNIT_BUILD=1)

define MICROFORGE_DRIVERS_INSTALL_STAGING_CMDS
	$(INSTALL) -D -m 0644 $(@D)/include/uapi/mftemp_uapi.h \
		$(STAGING_DIR)/usr/include/microforge/mftemp_uapi.h
endef

$(eval $(kernel-module))
$(eval $(generic-package))
