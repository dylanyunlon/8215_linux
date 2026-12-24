TARGET := arm
CC=$(TC_PREFIX)gcc

PWD:=$(shell pwd)
CUR_DIR := $(shell pwd)

# ---- output: libmsdkclient.so ----
LOCAL_MODULE := libmsdkclient.so

# mps_ipc_client.cpp + multimedia/ipc/utils/*.cpp compiled inline so that
# libmsdkclient.so has zero dependency on connectivity/universal_utils.
# MULTIMEDIA_IPC_DIR is passed by the buildroot .mk file when this package
# is staged to out/build/ac83xx/msdkclient-1.0/ (where ../ipc does not
# exist); falls back to ../ipc for in-source builds.
MULTIMEDIA_IPC_DIR ?= $(CUR_DIR)/../ipc

LOCAL_SRC_FILES := \
  $(CUR_DIR)/src/atcmediaplayerpriv.cpp \
  $(MULTIMEDIA_IPC_DIR)/src/mps_ipc_client.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/cmessage.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/cmessagehandler.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/crawstring.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/clog.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/cautothread.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/cconditionlock.cpp \
  $(MULTIMEDIA_IPC_DIR)/utils/src/stringutils.cpp

LOCAL_INCLUDES := \
  $(CUR_DIR)/include \
  $(SYSROOT_DIR)/usr/include/ \
  $(CUR_DIR)/../graphics/surface/surface/include \
  $(MULTIMEDIA_IPC_DIR)/include \
  $(MULTIMEDIA_IPC_DIR)/utils/include \
  $(CUR_DIR)/../mediaplayerserver/mediaplayerservice/include

LOCAL_LIB_PATH := $(SYSROOT_DIR)/usr/lib

# No external libuniversal_utils: utils are inlined above.
LOCAL_SHARE_LIBRARIES := -lpthread -lsurface_atc

CFLAGS += -fPIC -fpermissive -std=c++11
CFLAGS += -Os -ffunction-sections -fdata-sections -fomit-frame-pointer
CFLAGS += -Wl,--gc-sections

OBJS := $(LOCAL_SRC_FILES:.cpp=.o)
INCLUDE_FLAGS += $(addprefix -I,$(LOCAL_INCLUDES))

all: $(LOCAL_MODULE)
	$(MAKE) --directory=test

$(LOCAL_MODULE): $(OBJS)
	$(CC) -shared -o $@ $^ -L$(LOCAL_LIB_PATH) $(LOCAL_SHARE_LIBRARIES) -lstdc++

%.o:%.cpp
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -c $< -o $@

.PHONY: clean
clean:
	rm -f $(OBJS)
	rm -f $(LOCAL_MODULE)
	$(MAKE) --directory=test clean
