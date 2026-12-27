################################################################################
#
# microforge-services
#
################################################################################

MICROFORGE_SERVICES_VERSION = 1.0.0
MICROFORGE_SERVICES_SITE = $(BR2_EXTERNAL_MICROFORGE_PATH)/../services
MICROFORGE_SERVICES_SITE_METHOD = local
MICROFORGE_SERVICES_LICENSE = MIT
MICROFORGE_SERVICES_DEPENDENCIES = microforge-apps microforge-drivers
MICROFORGE_SERVICES_CONF_OPTS = \
	-DMICROFORGE_UAPI_DIR=$(STAGING_DIR)/usr/include/microforge \
	-DMICROFORGE_COMMON_INCLUDE=$(STAGING_DIR)/usr/include/microforge \
	-DMICROFORGE_COMMON_LIB=$(STAGING_DIR)/usr/lib/libmfcommon.a \
	-DCMAKE_BUILD_TYPE=Release

$(eval $(cmake-package))
