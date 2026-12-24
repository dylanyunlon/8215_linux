TARGET := arm
CUR_DIR := $(shell pwd)
TARGET_TOP ?= $(CUR_DIR)/..
export KERNEL_TOPDIR

LOCAL_SRC_FILES := $(wildcard $(CUR_DIR)/*.cpp)

# msdkclient proxy header + surface headers (for IAtcSurface / atc_createsurface)
LOCAL_INCLUDES := \
  $(CUR_DIR)/../include \
  $(CUR_DIR)/../../graphics/surface/surface/include \
  $(SYSROOT_DIR)/usr/include/ \
  $(SYSROOT_DIR)/usr/lib/glib-2.0/include/ \
  $(SYSROOT_DIR)/usr/include/glib-2.0/ \
  $(KERNEL_TOPDIR)/include/media/atc/ \
  $(KERNEL_TOPDIR)/drivers/ \
  $(KERNEL_TOPDIR)/drivers/misc/atc/inc/

LOCAL_LIB_PATH := -L$(CUR_DIR)/..

# libmsdkclient now inlines multimedia/ipc/utils (no external libuniversal_utils)
LOCAL_SHARE_LIBRARIES := -lmsdkclient -lsurface_atc -lpthread

LOCAL_MODULE := atcmediaplaydemo_ipc
LFLAGS := -L$(TARGET_TOP)/

.PHONY: all clean install
all: $(LOCAL_MODULE)

LOCAL_OBJS := $(notdir $(LOCAL_SRC_FILES:.cpp=.o))
INCLUDE_FLAGS += $(addprefix -I,$(LOCAL_INCLUDES))
vpath %.h $(LOCAL_INCLUDES)

CFLAGS += -fPIC -Wall -std=c++11

$(LOCAL_MODULE): $(LOCAL_OBJS)
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -lstdc++ $(LFLAGS) $(LOCAL_SHARE_LIBRARIES) $^ -o $(TARGET_TOP)/$@

%.o:%.cpp
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -lstdc++ $(LFLAGS) -c $< -o $@

.PHONY: clean
clean:
	rm -f $(LOCAL_OBJS)
	rm -f $(LOCAL_MODULE)
