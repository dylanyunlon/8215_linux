PWD:=$(shell pwd)
CUR_DIR := $(shell pwd)
export KERNEL_TOPDIR

# ============================================================
# 1) 播放器内核库 libatcmediaplayer.so
# ============================================================
LOCAL_SRC_FILES := $(CUR_DIR)/src/atcmediaplayer.cpp \
  $(CUR_DIR)/src/atcaudiocodechelper.cpp \
  $(CUR_DIR)/src/atcplayerdecoder.cpp \
  $(CUR_DIR)/src/atcplayerrenderer.cpp \
  $(CUR_DIR)/src/atcstctimesource.cpp

LOCAL_INCLUDES := $(CUR_DIR)/include/

LOCAL_INCLUDES += \
  $(CUR_DIR)/../libatcextractor/include \
  $(CUR_DIR)/../directrender-1.0/include \
  $(CUR_DIR)/../directrender-1.0/src/utils \
  $(CUR_DIR)/../mmisc-1.0/include \
  $(CUR_DIR)/../mmisc/AMessage/include \
  $(CUR_DIR)/../atcmultimedia-1.0/include \
  $(CUR_DIR)/../atcomx-1.0/openmax/ \
  $(KERNEL_TOPDIR)/include/media/atc/ \
  $(KERNEL_TOPDIR)/drivers/ \
  $(KERNEL_TOPDIR)/drivers/misc/atc/inc/

LOCAL_INSTALL_FILES := $(wildcard include/*.h)

LOCAL_MODULE := libatcmediaplayer.so

LOCAL_LIB_PATH := $(SYSROOT_DIR)/usr/lib

LOCAL_SHARE_LIBRARIES := -latcmmisc -lsurface_atc -lpthread -latcextractor -ldirectrender -L$(CUR_DIR)/../mmisc/AMessage -lAmessage

include $(BUILD_SHARED_LIBRARY)

# ============================================================
# 2) mediaplayerserver daemon 可执行文件
# ============================================================
MPS_DAEMON := mediaplayerserver
MPS_DAEMON_OBJS := daemon.o atcmediaplayerstubimpl.o

# multimedia IPC: link against staged libatcmmipc.so (headers staged to
# sysroot/usr/include via atcmmipc.mk). Fallback source include paths make
# in-source builds work too.
MULTIMEDIA_IPC_DIR ?= $(CUR_DIR)/../ipc
MPS_IPC_INC := -I$(SYSROOT_DIR)/usr/include \
  -I$(MULTIMEDIA_IPC_DIR)/include -I$(MULTIMEDIA_IPC_DIR)/utils/include

MPS_INC := -I$(CUR_DIR)/include -I$(CUR_DIR)/mediaplayerservice/include \
  -I$(CUR_DIR)/../libatcextractor/include \
  -I$(CUR_DIR)/../directrender-1.0/include -I$(CUR_DIR)/../directrender-1.0/src/utils \
  -I$(CUR_DIR)/../mmisc-1.0/include -I$(CUR_DIR)/../mmisc/AMessage/include \
  -I$(CUR_DIR)/../atcmultimedia-1.0/include -I$(CUR_DIR)/../atcomx-1.0/openmax/ \
  -I$(CUR_DIR)/../graphics/surface/surface/include \
  -I$(KERNEL_TOPDIR)/include/media/atc/ -I$(KERNEL_TOPDIR)/drivers/ \
  -I$(KERNEL_TOPDIR)/drivers/misc/atc/inc/ \
  $(MPS_IPC_INC)
MPS_LIBS := -L$(SYSROOT_DIR)/usr/lib -latcmediaplayer -latcmmipc -lsurface_atc -latcmmisc \
  -latcextractor -ldirectrender -L$(CUR_DIR)/../mmisc/AMessage -lAmessage \
  -lpthread -lstdc++

# ---- common flags ----
LOCAL_OBJS := $(LOCAL_SRC_FILES:.c=.o)
LOCAL_OBJS := $(LOCAL_OBJS:.cpp=.o)
INCLUDE_FLAGS += $(addprefix -I,$(LOCAL_INCLUDES))
vpath %.h $(LOCAL_INCLUDES)

CFLAGS += -Os -ffunction-sections -fdata-sections -fomit-frame-pointer -fPIC -Wall
LFLAGS += -Wl,--gc-sections

.PHONY: all lib daemon clean
all: lib daemon

# ---- 内核库 ----
lib: $(LOCAL_MODULE)

daemon: $(MPS_DAEMON)

# ---- 内核库 ----
$(LOCAL_MODULE): $(LOCAL_OBJS)
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -shared $(LFLAGS) $^ -o $@ $(LOCAL_SHARE_LIBRARIES)
	$(MAKE) --directory=test

%.o:%.c
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) $(LFLAGS) -c $< -o $@

%.o:%.cpp
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) $(LFLAGS) -c $< -o $@

# ---- daemon ----
daemon.o: $(CUR_DIR)/daemon.cpp
	$(CC) $(MPS_INC) $(CFLAGS) -c $< -o $@

atcmediaplayerstubimpl.o: $(CUR_DIR)/mediaplayerservice/src/atcmediaplayerstubimpl.cpp
	$(CC) $(MPS_INC) $(CFLAGS) -c $< -o $@

$(MPS_DAEMON): $(MPS_DAEMON_OBJS)
	$(CC) -o $@ $(MPS_DAEMON_OBJS) $(MPS_LIBS)

.PHONY: clean
clean:
	rm -f $(LOCAL_OBJS)
	rm -f $(LOCAL_MODULE)
	rm -f $(MPS_DAEMON_OBJS)
	rm -f $(MPS_DAEMON)
