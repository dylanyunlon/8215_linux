################################################################################
#
# videoplayer - Local video player engine
#
################################################################################

VIDEOPLAYER_VERSION = 1.0
VIDEOPLAYER_SITE = $(TOPDIR)/../source/packages/application/videoplayer
VIDEOPLAYER_SITE_METHOD = local
VIDEOPLAYER_ALWAYS_BUILD = YES
VIDEOPLAYER_INSTALL_STAGING = YES
VIDEOPLAYER_DEPENDENCIES += atcmediaplayer alsa-lib zlib

VIDEOPLAYER_MAKE_OPTS = \
	TOPDIR=$(TOPDIR)/.. \
	CC=$(TOPDIR)/../out/host/bin/arm-buildroot-linux-gnueabi-g++ \
	CC_C=$(TOPDIR)/../out/host/bin/arm-buildroot-linux-gnueabi-gcc \
	SYSROOT_DIR=$(TOPDIR)/../out/host/arm-buildroot-linux-gnueabi/sysroot

define VIDEOPLAYER_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) $(VIDEOPLAYER_MAKE_OPTS) all
endef

define VIDEOPLAYER_INSTALL_STAGING_CMDS
	$(INSTALL) -m 0755 -D $(@D)/libvideoplayer.so $(STAGING_DIR)/usr/lib/libvideoplayer.so
	$(INSTALL) -m 0644 -D $(@D)/video_player.h $(STAGING_DIR)/usr/include/video_player.h
endef

define VIDEOPLAYER_INSTALL_TARGET_CMDS
	$(INSTALL) -m 0755 -D $(STAGING_DIR)/usr/lib/libvideoplayer.so $(TARGET_DIR)/usr/lib/libvideoplayer.so
	$(INSTALL) -m 0755 -D $(@D)/video_app_cli $(TARGET_DIR)/usr/bin/video_app_cli
endef

$(eval $(generic-package))
