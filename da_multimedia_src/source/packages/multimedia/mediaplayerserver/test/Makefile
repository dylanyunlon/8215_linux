TARGET := arm
CUR_DIR := $(shell pwd)
TARGET_TOP ?= $(CUR_DIR)/..
export KERNEL_TOPDIR


LOCAL_SRC_FILES := $(wildcard $(CUR_DIR)/*.cpp)

LOCAL_INCLUDES :=  $(SYSROOT_DIR)/usr/include/ \
                   ./../include \
  $(CUR_DIR)/../../directrender-1.0/include \
  $(CUR_DIR)/../../directrender-1.0/src/utils \
  $(SYSROOT_DIR)/usr/lib/glib-2.0/include/ \
  $(SYSROOT_DIR)/usr/include/glib-2.0/ \
  $(KERNEL_TOPDIR)/include/media/atc/ \
  $(KERNEL_TOPDIR)/drivers/ \
  $(KERNEL_TOPDIR)/drivers/misc/atc/inc/

LOCAL_LIB_PATH := -L$(CUR_DIR)/..

LOCAL_SHARE_LIBRARIES := -lsurface_atc -lpthread -latcmultimedia -ldirectrender -latcmediaplayer

LOCAL_MODULE := atcmediaplaydemo
LFLAGS :=-L$(TARGET_TOP)/

.PHONY: all clean install
all : $(LOCAL_MODULE)

LOCAL_OBJS := $(notdir $(LOCAL_SRC_FILES:.cpp=.o))
INCLUDE_FLAGS      += $(addprefix -I,$(LOCAL_INCLUDES))
vpath %.h $(LOCAL_INCLUDES)

CFLAGS += -fPIC -Wall

$(LOCAL_MODULE) : $(LOCAL_OBJS)
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -lstdc++ $(LFLAGS) $(LOCAL_SHARE_LIBRARIES) $^ -o $(TARGET_TOP)/$@ 

%.o:%.cpp
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -lstdc++ $(LFLAGS) -c $< -o $@
	
.PHONY : clean
clean :
	rm -f $(LOCAL_OBJS)
	rm -f $(LOCAL_MODULE)
