################################################################################
#
# microforge-apps
#
################################################################################

MICROFORGE_APPS_VERSION = 1.0.0
MICROFORGE_APPS_SITE = $(BR2_EXTERNAL_MICROFORGE_PATH)/../userspace
MICROFORGE_APPS_SITE_METHOD = local
MICROFORGE_APPS_LICENSE = MIT
MICROFORGE_APPS_INSTALL_STAGING = YES
MICROFORGE_APPS_DEPENDENCIES = microforge-drivers
MICROFORGE_APPS_CONF_OPTS = \
	-DMICROFORGE_UAPI_DIR=$(STAGING_DIR)/usr/include/microforge \
	-DCMAKE_BUILD_TYPE=Release

$(eval $(cmake-package))
