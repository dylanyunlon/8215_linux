TOPDIR      ?= $(shell cd ../../../.. && pwd)
CC          ?= $(TOPDIR)/out/host/bin/arm-buildroot-linux-gnueabi-g++
CC_C        ?= $(TOPDIR)/out/host/bin/arm-buildroot-linux-gnueabi-gcc
SYSROOT_DIR ?= $(TOPDIR)/out/host/arm-buildroot-linux-gnueabi/sysroot
STRIP       ?= $(patsubst %-g++,%-strip,$(CC))
CROSS       ?= $(patsubst %g++,%,$(CC))
HCN_VIDEO_SOFT ?= 1
HOST_CHECK  ?= 0
FFMPEG_TARBALL ?= $(TOPDIR)/buildroot/dl/ffmpeg/ffmpeg-9.1.tar.gz
FFMPEG_OLD_TARBALL ?= $(TOPDIR)/buildroot/dl/ffmpeg/ffmpeg-3.4.5.tar.xz

TARGET      = libvideoplayer.so
CLI         = video_app_cli
CPP_SRCS    = video_player.cpp video_hw.cpp video_probe.cpp video_soft.cpp video_alsa.cpp video_convert.cpp
C_SRCS      = video_reason.c video_caps.c
OBJS        = $(CPP_SRCS:.cpp=.o) $(C_SRCS:.c=.o)

FF_PREFIX   ?= $(CURDIR)/ffmpeg/prefix
FF_LIBS     = avformat avcodec swscale swresample avutil
FF_A        = $(foreach l,$(FF_LIBS),$(FF_PREFIX)/lib/lib$(l).a)
FF_OLD_PREFIX ?= $(CURDIR)/ffmpeg/prefix_old
FF_OLD_A    = $(foreach l,$(FF_LIBS),$(FF_OLD_PREFIX)/lib/lib$(l).a)

CFLAGS      = -Wall -Wextra -Wno-unused-parameter -fPIC -O2
CFLAGS     += -I. -I$(TOPDIR)/prebuild/atcsurface/include
CFLAGS     += -DHCN_VIDEO_ALSA
ifeq ($(HCN_VIDEO_SOFT),1)
CFLAGS     += -DHCN_VIDEO_FFMPEG -DHCN_VIDEO_SOFT -I$(FF_PREFIX)/include
endif
ifeq ($(HOST_CHECK),1)
CFLAGS     += -Itests/stub
OBJS       += tests/stub_vendor.o tests/fake_surface.o
else
CFLAGS     += --sysroot=$(SYSROOT_DIR)
CFLAGS     += -idirafter $(TOPDIR)/prebuild/multimedia/mediaplayerserver/include
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/libatcmultimedia/include
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/mmisc/include
CFLAGS     += -I$(TOPDIR)/prebuild/multimedia/mmisc/osal/include
CFLAGS     += -I$(TOPDIR)/source/packages/multimedia/directrender/include
CFLAGS     += -I$(TOPDIR)/source/kernel/kernel-3.18/include/media/atc
CFLAGS     += -I$(TOPDIR)/source/kernel/kernel-3.18/drivers/misc/atc/inc
endif
CXXFLAGS    = $(CFLAGS) -std=c++14 -fexceptions -Wno-reorder -Wno-sign-compare

LDFLAGS     = -shared -fPIC -Wl,--version-script=libvideoplayer.map -Wl,--exclude-libs,ALL
ifeq ($(HOST_CHECK),0)
LDFLAGS    += --sysroot=$(SYSROOT_DIR) -L$(SYSROOT_DIR)/usr/lib -L$(TOPDIR)/prebuild/atcsurface
LDFLAGS    += -lmsdkclient -lsurface_atc
endif
ifeq ($(HCN_VIDEO_SOFT),1)
LDFLAGS    += -Wl,--start-group $(FF_A) -Wl,--end-group -lz
endif
LDFLAGS    += -lasound -lpthread -lm -ldl -latomic

BENCH       = video_convert_bench
BENCH_DEC   = video_decode_bench
BENCH_DEC_OLD = video_decode_bench_old

all: $(TARGET) $(CLI) $(BENCH) $(BENCH_DEC)
ifneq ($(wildcard $(FFMPEG_OLD_TARBALL)),)
ifeq ($(HCN_VIDEO_SOFT),1)
all: $(BENCH_DEC_OLD)
endif
endif

$(FF_PREFIX)/lib/libavcodec.a:
	FFMPEG_TARBALL=$(FFMPEG_TARBALL) FFMPEG_OUT=$(FF_PREFIX) FFMPEG_WORK=$(CURDIR)/ffmpeg/work \
	CROSS_PREFIX=$(if $(filter 0,$(HOST_CHECK)),$(CROSS),) SYSROOT_DIR=$(SYSROOT_DIR) \
	sh ffmpeg/build_ffmpeg.sh

$(FF_OLD_PREFIX)/lib/libavcodec.a:
	FFMPEG_TARBALL=$(FFMPEG_OLD_TARBALL) FFMPEG_OUT=$(FF_OLD_PREFIX) FFMPEG_WORK=$(CURDIR)/ffmpeg/work_old FFMPEG_EXTRA="--disable-postproc" \
	CROSS_PREFIX=$(if $(filter 0,$(HOST_CHECK)),$(CROSS),) SYSROOT_DIR=$(SYSROOT_DIR) \
	sh ffmpeg/build_ffmpeg.sh

ifeq ($(HCN_VIDEO_SOFT),1)
$(OBJS): $(FF_PREFIX)/lib/libavcodec.a
endif

$(TARGET): $(OBJS) libvideoplayer.map
	$(CC) $(OBJS) -o $@ $(LDFLAGS)
	@echo "[videoplayer] Built: $@"

$(CLI): video_app_cli.c $(TARGET)
	$(CC_C) $(CFLAGS) -std=gnu11 video_app_cli.c -o $@ -L. -lvideoplayer -lpthread -Wl,-rpath,/usr/lib -Wl,-rpath,'$$ORIGIN' $(if $(filter 0,$(HOST_CHECK)),--sysroot=$(SYSROOT_DIR),)

ifeq ($(HOST_CHECK),0)
video_convert.o: CXXFLAGS += -mfpu=neon
endif

$(BENCH): convert_bench.cpp video_convert.cpp video_convert.h
	$(CC) $(CXXFLAGS) $(if $(filter 0,$(HOST_CHECK)),-mfpu=neon,) convert_bench.cpp video_convert.cpp -o $@ $(if $(filter 0,$(HOST_CHECK)),--sysroot=$(SYSROOT_DIR),) -lm

$(BENCH_DEC): video_decode_bench.cpp $(FF_PREFIX)/lib/libavcodec.a
	$(CC) $(CXXFLAGS) video_decode_bench.cpp -o $@ -Wl,--start-group $(FF_A) -Wl,--end-group -lz -lm -lpthread -latomic $(if $(filter 0,$(HOST_CHECK)),--sysroot=$(SYSROOT_DIR),)

$(BENCH_DEC_OLD): video_decode_bench.cpp $(FF_OLD_PREFIX)/lib/libavcodec.a
	$(CC) $(subst -I$(FF_PREFIX)/include,-I$(FF_OLD_PREFIX)/include,$(CXXFLAGS)) video_decode_bench.cpp -o $@ -Wl,--start-group $(FF_OLD_A) -Wl,--end-group -lz -lm -lpthread -latomic $(if $(filter 0,$(HOST_CHECK)),--sysroot=$(SYSROOT_DIR),)

%.o: %.cpp
	$(CC) $(CXXFLAGS) -c $< -o $@

%.o: %.c
	$(CC_C) $(CFLAGS) -std=c11 -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET) $(CLI) $(BENCH) $(BENCH_DEC) $(BENCH_DEC_OLD)

install: $(TARGET) $(CLI)
	install -m 0755 -D $(TARGET) $(STAGING_DIR)/usr/lib/$(TARGET)
	install -m 0644 -D video_player.h $(STAGING_DIR)/usr/include/video_player.h

.PHONY: all clean install
