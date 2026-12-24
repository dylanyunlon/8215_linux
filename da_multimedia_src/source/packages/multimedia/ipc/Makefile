PWD := $(shell pwd)
CUR_DIR := $(shell pwd)
export KERNEL_TOPDIR

# libatcmmipc.so: multimedia self-contained IPC library (abstract-socket
# based client/service + CMessage / CMessageHandler helpers). Namespace
# atc_mm_ipc. No dependency on connectivity/universal_utils.
LOCAL_SRC_FILES := $(CUR_DIR)/src/mps_ipc_client.cpp \
                   $(CUR_DIR)/src/mps_ipc_service.cpp \
                   $(CUR_DIR)/utils/src/cmessage.cpp \
                   $(CUR_DIR)/utils/src/cmessagehandler.cpp \
                   $(CUR_DIR)/utils/src/crawstring.cpp \
                   $(CUR_DIR)/utils/src/clog.cpp \
                   $(CUR_DIR)/utils/src/cautothread.cpp \
                   $(CUR_DIR)/utils/src/cconditionlock.cpp \
                   $(CUR_DIR)/utils/src/stringutils.cpp

LOCAL_INCLUDES := $(CUR_DIR)/include \
                  $(CUR_DIR)/utils/include

LOCAL_MODULE := libatcmmipc.so

LOCAL_LIB_PATH := $(TARGET_TOP)/lib

LOCAL_SHARE_LIBRARIES := -lpthread -lstdc++

include $(BUILD_SHARED_LIBRARY)

.PHONY: all clean
all: $(LOCAL_MODULE)

LOCAL_OBJS := $(LOCAL_SRC_FILES:.cpp=.o)
INCLUDE_FLAGS += $(addprefix -I,$(LOCAL_INCLUDES))
vpath %.h $(LOCAL_INCLUDES)

CFLAGS += -Os \
          -ffunction-sections \
          -fdata-sections \
          -fomit-frame-pointer

LFLAGS += -Wl,--gc-sections

CFLAGS += -fPIC -Wall

$(LOCAL_MODULE): $(LOCAL_OBJS)
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) -shared $(LFLAGS) $^ -o $@ $(LOCAL_SHARE_LIBRARIES)

%.o:%.cpp
	$(CC) $(INCLUDE_FLAGS) $(CFLAGS) $(LFLAGS) -c $< -o $@

.PHONY: clean
clean:
	rm -f $(LOCAL_OBJS)
	rm -f $(LOCAL_MODULE)
