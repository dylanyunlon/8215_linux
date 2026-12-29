TOP      := $(abspath ../../../../..)
V        := $(abspath ..)
SAN      ?=
CXX      ?= g++
CC       ?= gcc
OUT      ?= /tmp/videoplayer_tests
SAMPLES  ?= /tmp/vsamples
FFPREFIX ?=
INC      := -I$(V) -I$(V)/tests -I$(V)/tests/stub -I$(TOP)/prebuild/atcsurface/include
ifneq ($(FFPREFIX),)
INC      += -I$(FFPREFIX)/include
FF       := -L$(FFPREFIX)/lib -lavformat -lavcodec -lswscale -lswresample -lavutil -lz
else
FF       := -lavformat -lavcodec -lavutil -lswscale -lswresample
endif
CFLAGS   := -std=c11 -g -O1 -Wall -Wextra $(INC) $(SAN)
CXXFLAGS := -std=c++14 -g -O1 -Wall -Wextra -Wno-unused-parameter -pthread $(INC) $(SAN)
COMMON_C := $(OUT)/reason.o $(OUT)/caps.o $(OUT)/fsurf.o
CORE     := $(V)/video_player.cpp $(V)/video_hw.cpp $(V)/video_probe.cpp $(V)/video_soft.cpp $(V)/video_alsa.cpp $(V)/video_convert.cpp $(V)/tests/stub_vendor.cpp

all: $(OUT)/test_hw $(OUT)/test_probe $(OUT)/test_soft $(OUT)/test_convert

$(OUT):
	mkdir -p $(OUT)

$(OUT)/reason.o: $(V)/video_reason.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/caps.o: $(V)/video_caps.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/fsurf.o: $(V)/tests/fake_surface.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/test_hw: $(CORE) $(V)/tests/test_hw.cpp $(COMMON_C)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(OUT)/test_probe: $(CORE) $(V)/tests/test_probe.cpp $(COMMON_C)
	$(CXX) $(CXXFLAGS) -DHCN_VIDEO_FFMPEG $^ $(FF) -o $@

$(OUT)/test_soft: $(CORE) $(V)/tests/test_soft.cpp $(COMMON_C)
	$(CXX) $(CXXFLAGS) -DHCN_VIDEO_FFMPEG -DHCN_VIDEO_SOFT -DHCN_VIDEO_ALSA $^ $(FF) -lasound -o $@

$(OUT)/test_convert: $(V)/tests/test_convert.cpp $(V)/video_convert.cpp
	$(CXX) $(CXXFLAGS) $^ $(FF) -o $@

samples:
	sh $(V)/tests/make_samples.sh $(SAMPLES)

clean:
	rm -rf $(OUT)

.PHONY: all samples clean
