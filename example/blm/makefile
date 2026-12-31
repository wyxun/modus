# Modus V0.7 BLM. Default target runs in memory. No hardware targets.
.DEFAULT_GOAL := test
CHIP ?= at32f4
HOST_CC ?= gcc
HOST_OPT ?= -O2
LLVM_PATH ?=
ARM_OPT ?= -Oz
MODUS_ROOT := ../..
MODUS_CLASS_CLOCK_ENABLE := 0
ifeq ($(filter arm release check-size,$(MAKECMDGOALS)),)
MODUS_HOST := 1
endif
include $(MODUS_ROOT)/modus.mk

ifeq ($(CHIP),at32f4)
CHIP_DEFINE := -DAT32F407xx
else ifeq ($(CHIP),stm32g4)
CHIP_DEFINE := -DSTM32G431xx
else
$(error Unsupported CHIP=$(CHIP). Use at32f4 or stm32g4)
endif

OUT := build/$(CHIP)
PORT := port/$(CHIP)
ELF := $(OUT)/blm.elf
BIN := $(OUT)/blm.bin
SIM := $(OUT)/sim
HOST_LDFLAGS := -Wl,-T,$(MODUS_ROOT)/tests/init_infos.ld
ifeq ($(OS),Windows_NT)
SHELL := cmd.exe
PYTHON ?= python
SIM := $(SIM).exe
MKDIR = if not exist "$(subst /,\,$@)" mkdir "$(subst /,\,$@)"
else
PYTHON ?= python3
MKDIR = mkdir -p "$@"
endif

COMMON := core/blm.c core/blm_protocol.c $(MODUS_SRCS)
FLAGS := -std=gnu11 -Wall -Wextra -Werror -I. $(CHIP_DEFINE) \
         $(MODUS_INCLUDES) $(MODUS_CFLAGS)
ARM_FLAGS := --target=armv7em-none-eabi -mcpu=cortex-m4 -mthumb \
             -mfpu=fpv4-sp-d16 -mfloat-abi=hard \
             -ffunction-sections -fdata-sections -g
ARM_SOURCES := main.c port/blm_board.c $(PORT)/startup_$(CHIP).c \
               $(PORT)/blm_port_$(CHIP).c $(COMMON)
CASES := boot button retry full large timeout stack thumb range \
         erase short corrupt unlock lock tx cancel early trailer tamper
CHECKS := $(addprefix case-,$(CASES))

.PHONY: all test sim $(CHECKS) arm arm-check release check-size clean
all: test
test: $(CHECKS)
$(CHECKS): sim
	@$(SIM) $(@:case-%=%)

# One build per invocation, including all sources for this configuration.
sim: | $(OUT)
	$(HOST_CC) $(FLAGS) $(HOST_OPT) -DMTIME_RAW_SOURCE=blm_sim_ticks \
	    tests/sim.c $(COMMON) $(HOST_LDFLAGS) -o $(SIM)

arm: | $(OUT)
	$(LLVM_PATH)clang $(FLAGS) $(ARM_FLAGS) $(ARM_OPT) $(ARM_SOURCES) \
	    -T$(PORT)/linker.ld -Wl,--gc-sections,-Map=$(OUT)/blm.map -o $(ELF)
	$(LLVM_PATH)llvm-objcopy -O binary $(ELF) $(BIN)
	$(LLVM_PATH)llvm-size $(ELF)

release: arm
check-size: arm
	$(PYTHON) tests/check_arm.py $(CHIP) $(BIN) $(LLVM_PATH)llvm-nm

arm-check:
	$(MAKE) check-size CHIP=at32f4
	$(MAKE) check-size CHIP=stm32g4

$(OUT):
	$(MKDIR)

clean:
	$(PYTHON) -c "from pathlib import Path; [Path(p).unlink(missing_ok=True) for p in '$(SIM) $(ELF) $(BIN) $(OUT)/blm.map'.split()]"
