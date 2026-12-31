# Linux / WSL, local MShell console and a separate binary UART.
MODUS_ROOT ?= ../..
MODUS_HOST := 1
MSHELL_ENABLE := 1
MODUS_USE_LOG := 1
MODUS_CLASS_CLOCK_ENABLE := 0
include $(MODUS_ROOT)/modus.mk

TARGET := build/demo
PYTHON ?= python3
CFLAGS ?= -O2 -Wall -Wextra -Werror

.PHONY: all test clean
all:
	mkdir -p build
	$(CC) -std=gnu11 -DLINUX_POSIX $(CPPFLAGS) $(MODUS_INCLUDES) \
	    $(MODUS_CFLAGS) $(CFLAGS) main.c $(MODUS_SRCS) \
	    -Wl,-T,$(MODUS_ROOT)/tests/init_infos.ld $(LDFLAGS) $(LDLIBS) \
	    -o $(TARGET)

test: all
	$(PYTHON) tests/test_pty.py ./$(TARGET)

clean:
	$(RM) $(TARGET)
