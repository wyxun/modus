# BLM Bootloader Makefile
# Supported chips: stm32g4, at32f4
# Usage: make CHIP=stm32g4   (default)
#        make CHIP=at32f4
# Toolchain: LLVM Embedded Toolchain for Arm (clang)

# Chip selection (default: stm32g4)
CHIP ?= at32f4

# OS sensing
ifeq ($(OS),Windows_NT)
    SHELL = cmd.exe
    SW_ROOT ?= D:/software
    LLVM_PATH = $(SW_ROOT)/llvm_for_arm/bin/
    MKDIR = if not exist $(subst /,\,$(BUILD_DIR)) mkdir $(subst /,\,$(BUILD_DIR))
    RMDIR = if exist build rd /s /q build
    # Tools
    OPENOCD_BIN     = $(SW_ROOT)/msys64/mingw64/bin/openocd-at32.exe
    OPENOCD_SCRIPTS = $(SW_ROOT)/msys64/mingw64/share/openocd/scripts
    OPENOCD_CMD = $(OPENOCD_BIN) -s $(OPENOCD_SCRIPTS) \
                  -f $(OPENOCD_INTERFACE) -c "cmsis_dap_backend hid" \
                  -f $(OPENOCD_TARGET) -c "adapter speed 8000"
    NM = $(LLVM_PATH)llvm-nm.exe
else
    # Linux/WSL
    LLVM_PATH = ~/llvm_for_arm/bin/
    MKDIR = mkdir -p $(BUILD_DIR)
    RMDIR = rm -rf build
    OPENOCD_CMD = openocd -f $(OPENOCD_INTERFACE) \
                  -c "cmsis_dap_backend hid" -f $(OPENOCD_TARGET)
    NM = $(LLVM_PATH)llvm-nm
endif

# Toolchain commands
CC = $(LLVM_PATH)clang
AS = $(LLVM_PATH)clang
CP = $(LLVM_PATH)llvm-objcopy
SZ = $(LLVM_PATH)llvm-size
AR = $(LLVM_PATH)llvm-ar
LD = $(LLVM_PATH)clang

# Project name
TARGET = blm

# Directories
MODUS_ROOT = ../..
LIB_DIR = ../../lib

# ---------------------------------------------------------------------------
# Module enables — set BEFORE include so modus.mk can evaluate conditions
# ---------------------------------------------------------------------------

# BLM always needs mblinfo (bootloader shared info)
MBLINFO_ENABLE  = 1
# Enable mstorage for testing
MSTORAGE_ENABLE = 1

# Default: debug features enabled (F5 debugging)
MSHELL_ENABLE    = 1
MWAVEFORM_ENABLE = 1
MODUS_USE_LOG     = 1
MODUS_USE_ASSERT  = 1

# Release target — strip all debug
ifeq ($(filter release,$(MAKECMDGOALS)),release)
    MSHELL_ENABLE    = 0
    MWAVEFORM_ENABLE = 0
    MODUS_USE_LOG     = 0
    MODUS_USE_ASSERT  = 0
endif

# 使用 BLM 自带的 perfc_port_user.c 移植，关闭 MODUS 默认内置移植
MODUS_USE_DEFAULT_PERFC_PORT = 0

include $(MODUS_ROOT)/modus.mk

# Project-specific source files (platform-independent)
C_SOURCES = \
    main.c \
    perfc_port_user.c \
    core/blm.c \
    core/blm_protocol.c \
    $(LIB_DIR)/perf_counter/perf_counter.c

# Debug-only sources
ifneq ($(MSHELL_ENABLE),0)
    C_SOURCES += blm_shell_test.c
endif
ifneq ($(MWAVEFORM_ENABLE),0)
    C_SOURCES += blm_waveform_test.c
endif

# MODUS framework sources
C_SOURCES += $(MODUS_SRCS)

# Assembly sources (perf_counter SysTick wrapper)
ASM_SOURCES = \
    $(LIB_DIR)/perf_counter/systick_wrapper_gcc.S

# Target flags (shared for all Cortex-M4F)
TARGET_TRIPLE = --target=armv7em-none-eabi
CPU_FLAGS = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard

# ============================================================
# Chip-specific configuration
# ============================================================
ifeq ($(CHIP),stm32g4)
    # --- STM32G4 ---
    CHIP_DEF      = -DSTM32G431xx
    CHIP_SOURCES  = port/stm32g4/blm_port_stm32g4.c \
                    port/stm32g4/startup_stm32g4.c
    LDSCRIPT      = port/stm32g4/linker.ld
    OPENOCD_TARGET = target/stm32g4x.cfg
    OPENOCD_INTERFACE = interface/cmsis-dap.cfg
else ifeq ($(CHIP),at32f4)
    # --- AT32F4 ---
    CHIP_DEF      = -DAT32F407xx
    CHIP_SOURCES  = port/at32f4/blm_port_at32f4.c \
                    port/at32f4/startup_at32f4.c
    LDSCRIPT      = port/at32f4/linker.ld
    OPENOCD_TARGET = target/at32f407xx.cfg
    OPENOCD_INTERFACE = interface/cmsis-dap.cfg
else
    $(error Unsupported CHIP=$(CHIP). Use: stm32g4, at32f4)
endif

# Append chip-specific sources
C_SOURCES += $(CHIP_SOURCES)

# Build directory (per chip)
BUILD_DIR = build/$(CHIP)

# Optimization
# Default: -O0 (no optimization, F5 debugging friendly)
OPT = -O0

# Release target: -Oz (optimize for size)
ifeq ($(filter release,$(MAKECMDGOALS)),release)
    OPT = -Oz
endif

# C definitions
C_DEFS = \
    $(CHIP_DEF) \
    -D__PERFC_USE_USER_CUSTOM_PORTING__=1 \
    -D__C_LANGUAGE_EXTENSIONS_PERFC_PT__=1 \
    -D__PERFC_CFG_PORTING_INCLUDE__=\"perfc_port_user.h\" \
    -D__COMPILER_HAS_GNU_EXTENSIONS__=1 \
    -DTRACE_USE_LIBC_PRINTF=0

# Both the console and stand-alone logging include the trace backend.
ifneq ($(filter %/trace.c,$(MODUS_SRCS)),)
    C_DEFS += -DTRACE_MCU_WRITE_STRING(s)=SEGGER_RTT_WriteString(0,(s))
    C_DEFS += -DTRACE_MCU_WRITE_BUFFER(p,l)=SEGGER_RTT_Write(0,(p),(l))
endif

# MODUS module flags from modus.mk
C_DEFS += $(MODUS_CFLAGS)

# Include paths
C_INCLUDES = \
    -I. \
    -I./core \
    -I./port \
    -I./cmsis \
    -I$(LIB_DIR)/perf_counter \
    -I$(LIB_DIR)/plooc

# MODUS include paths from modus.mk
C_INCLUDES += $(MODUS_INCLUDES)

# Compiler flags
CFLAGS = $(TARGET_TRIPLE) $(CPU_FLAGS) $(C_DEFS) $(C_INCLUDES) $(OPT) -g
CFLAGS += -Wall -Wextra
C_DEFS += -DMODUS_CFG_USER_CONFIG_INCLUSION="\"userconfig.h\""
CFLAGS += -fdata-sections -ffunction-sections
CFLAGS += -fno-exceptions -fno-rtti
CFLAGS += -std=gnu11
CFLAGS += -Wno-compare-distinct-pointer-types -Wno-unused-variable -Wno-sign-compare -Wno-unused-command-line-argument -Wno-implicit-function-declaration

# Assembler flags
ASFLAGS = $(TARGET_TRIPLE) $(CPU_FLAGS) -g

# Linker flags
LDFLAGS = $(TARGET_TRIPLE) $(CPU_FLAGS)
LDFLAGS += -T$(LDSCRIPT)
LDFLAGS += -Wl,--gc-sections
LDFLAGS += -Wl,-Map=$(BUILD_DIR)/$(TARGET).map,--cref
LDFLAGS += -Wl,--wrap=SysTick_Handler
LDFLAGS += -nostartfiles
LDFLAGS += -lcrt0 -lc -lm -lsemihost

# Build targets
all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).bin size

release: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).bin size

OBJECTS = $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
OBJECTS += $(addprefix $(BUILD_DIR)/,$(notdir $(ASM_SOURCES:.S=.o)))
vpath %.c $(sort $(dir $(C_SOURCES)))
vpath %.S $(sort $(dir $(ASM_SOURCES)))

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -o $@ $<

$(BUILD_DIR)/%.o: %.S | $(BUILD_DIR)
	$(AS) -c $(ASFLAGS) -o $@ $<

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS)
	$(LD) $(OBJECTS) $(LDFLAGS) -o $@

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
$(BUILD_DIR)/$(TARGET).hex: $(BUILD_DIR)/$(TARGET).elf
	$(CP) -O ihex $< $@

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
	$(CP) -O binary $< $@

$(BUILD_DIR):
	$(MKDIR)

size: $(BUILD_DIR)/$(TARGET).elf
	$(SZ) $<

clean:
	$(RMDIR)

# Check size target
check-size: $(BUILD_DIR)/$(TARGET).elf
	@echo "Checking bootloader size (must be < 16KB)..."
	@$(SZ) $< | awk 'NR==2 {if ($$1 > 16384) {print "ERROR: Code size exceeds 16KB!"; exit 1} else {print "OK: Code size is " $$1 " bytes"}}'

flash: $(BUILD_DIR)/$(TARGET).hex
	$(OPENOCD_CMD) -c "program $< verify reset exit"

# Flash via already-running OpenOCD (e.g. RTT session), then restart RTT
flash-rtt: $(BUILD_DIR)/$(TARGET).hex
ifeq ($(OS),Windows_NT)
	@powershell -NoProfile -Command \
	    "$$hex = (Resolve-Path '$<').Path; \
	     $$c = New-Object System.Net.Sockets.TcpClient('localhost', 4444); \
	     $$s = $$c.GetStream(); \
	     $$w = New-Object System.IO.StreamWriter($$s); \
	     $$w.WriteLine(\"program $$hex verify reset\"); $$w.WriteLine('exit'); \
	     $$w.Flush(); Start-Sleep 2; $$c.Close()"
else
	@ABS=$$(realpath $<); \
	printf "program $$ABS verify reset\nexit\n" | nc -w 10 localhost 4444; \
	sleep 1; \
	printf "rtt stop\nrtt start\n" | nc -w 3 localhost 4444
endif

debug-server:
	$(OPENOCD_CMD)

debug: $(BUILD_DIR)/$(TARGET).elf
	gdb-multiarch -x debug.gdb $<

# RTT address from nm
ifeq ($(OS),Windows_NT)
    RTT_ADDR = $(shell powershell -NoProfile -Command "$$out = & '$(NM)' $(BUILD_DIR)/$(TARGET).elf 2>$$null | Select-String '_SEGGER_RTT$$' | Select-Object -First 1; if ($$out.Line -match '^([0-9a-fA-F]+)') { '0x' + $$matches[1] }")
else
    RTT_ADDR = $(shell $(NM) $(BUILD_DIR)/$(TARGET).elf 2>/dev/null | awk '/_SEGGER_RTT$$/ {print "0x"$$1}')
endif

# Print RTT address
rtt-addr: $(BUILD_DIR)/$(TARGET).elf
	@echo "RTT CB address: $(RTT_ADDR)"

# Start OpenOCD with RTT server on port 9090
rtt: $(BUILD_DIR)/$(TARGET).elf
	@echo "RTT CB address: $(RTT_ADDR)"
	$(OPENOCD_CMD) -c "tcl_port disabled" -c "init" -c 'rtt setup $(RTT_ADDR) 0xa8 "SEGGER RTT"' -c "rtt start" -c "rtt server start 9090 0" -c "rtt server start 9091 1"

# Print current config
info:
	@echo "CHIP     = $(CHIP)"
	@echo "BUILD    = $(BUILD_DIR)"
	@echo "LDSCRIPT = $(LDSCRIPT)"
	@echo "SOURCES  = $(CHIP_SOURCES)"

.PHONY: all release clean flash flash-rtt debug-server size check-size info rtt rtt-addr

