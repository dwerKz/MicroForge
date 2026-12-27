################################################################################
#
# microforge-tests
#
################################################################################

MICROFORGE_TESTS_VERSION = 1.0.0
MICROFORGE_TESTS_SITE = $(BR2_EXTERNAL_MICROFORGE_PATH)/../tests
MICROFORGE_TESTS_SITE_METHOD = local
MICROFORGE_TESTS_LICENSE = MIT
MICROFORGE_TESTS_DEPENDENCIES = microforge-drivers

define MICROFORGE_TESTS_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra -Werror -pthread \
		-I$(STAGING_DIR)/usr/include/microforge \
		$(@D)/test_drivers_c.c -o $(@D)/mf_test_drivers $(TARGET_LDFLAGS)
endef

define MICROFORGE_TESTS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/mf_test_drivers $(TARGET_DIR)/usr/bin/mf_test_drivers
endef

$(eval $(generic-package))
