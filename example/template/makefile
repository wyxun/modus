MODUS_ROOT ?= ../..
MODUS_HOST := 1
include $(MODUS_ROOT)/modus.mk

CC := gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror
HOST_FLAGS = -std=gnu11 -DMTIME_RAW_SOURCE=template_ClockRaw $(CPPFLAGS) \
             $(MODUS_INCLUDES) $(MODUS_CFLAGS) $(CFLAGS)
SOURCES := main.c template_class.c template_driver.c $(MODUS_SRCS)

# Retain the registration table even with LTO and section GC.
LINK_SCRIPT := -Wl,-T,$(MODUS_ROOT)/tests/init_infos.ld

ifeq ($(OS),Windows_NT)
    SHELL := cmd.exe
    EXE := .exe
endif
TARGET := build/template_demo$(EXE)
CALIBRATION := build/calibration$(EXE)

.PHONY: all run calibration test clean
all: | build
	$(CC) $(HOST_FLAGS) $(SOURCES) $(LINK_SCRIPT) \
	    $(LDFLAGS) $(LDLIBS) -o $(TARGET)

build:
	mkdir build

run: all
	./$(TARGET)

calibration: | build
	$(CC) $(HOST_FLAGS) calibration.c $(MODUS_ROOT)/src/mtime.c \
	    $(LDFLAGS) $(LDLIBS) -o $(CALIBRATION)
	./$(CALIBRATION)

test: run calibration

clean:
ifeq ($(OS),Windows_NT)
	if exist build\template_demo.exe del build\template_demo.exe
	if exist build\calibration.exe del build\calibration.exe
else
	$(RM) $(TARGET) $(CALIBRATION)
endif
