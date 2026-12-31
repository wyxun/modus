# MODUS V0.7. Set options before including this file, then append
# MODUS_SRCS, MODUS_INCLUDES and MODUS_CFLAGS to the board build.
ifndef MODUS_ROOT
MODUS_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
endif

MSHELL_ENABLE             ?= 0
MWAVEFORM_ENABLE          ?= 0
MSTORAGE_ENABLE           ?= 0
MODUS_USE_LOG             ?= 0
MODUS_USE_ASSERT          ?= 0
MODUS_HOST                ?= 0
MODUS_CLASS_CLOCK_ENABLE  ?= 1

# Size-tuning overrides (defaults; override with ?= or = in your Makefile)
# ---------------------------------------------------------------------------
MWAVEFORM_MAX_CHANNELS      ?= 16
MWAVEFORM_RTT_BUFFER_SIZE   ?= 1024
MWAVEFORM_FIFO_DEPTH        ?= 16
MWAVEFORM_DECIMATION        ?= 1
MWAVEFORM_BATCH_ENABLE      ?= 1
MWAVEFORM_BATCH_SIZE        ?= 64
MWAVEFORM_BATCH_DEPTH       ?= 128
MWAVEFORM_BATCH_FLUSH_MS    ?= 10
MLOG_MASK_DEFAULT            ?= 0x1F

# ---------------------------------------------------------------------------
# Static registration does not require mlist or a task scheduler.
MODUS_SRCS_CORE = \
    $(MODUS_ROOT)/src/modus.c \
    $(MODUS_ROOT)/src/mbase.c \
    $(MODUS_ROOT)/src/mtime.c \
    $(MODUS_ROOT)/src/mlog.c \
    $(MODUS_ROOT)/src/utilities/mringbuf.c

MODUS_SRCS_ARCH =
MODUS_SRCS_ARCH_DEBUG =
MODUS_SRCS_TRACE = \
    $(MODUS_ROOT)/src/mdebug/trace.c \
    $(MODUS_ROOT)/src/mdebug/trace_fmt.c \
    $(MODUS_ROOT)/src/mdebug/util_debug.c
MODUS_SRCS_DEBUG = \
    $(MODUS_ROOT)/src/mdebug/mshell.c \
    $(MODUS_ROOT)/src/mdebug/mshell_parse.c \
    $(MODUS_SRCS_TRACE)
MODUS_SRCS_WAVE = \
    $(MODUS_ROOT)/src/mdebug/mwaveform.c \
    $(MODUS_ROOT)/src/mdebug/mwaveform_protocol.c
MODUS_SRCS_STORAGE = $(MODUS_ROOT)/src/mstorage.c
MODUS_SRCS_RTT = $(MODUS_ROOT)/src/mdebug/segger_rtt/SEGGER_RTT.c

ifeq ($(MODUS_HOST),1)
MODUS_CFLAGS += -DMSHELL_USE_RTT_DEFAULT=0 -DTRACE_USE_LIBC_PRINTF=1
else
# Supply libc and the compiler runtime matching the target ABI.
MODUS_SRCS_ARCH_DEBUG += \
    $(MODUS_ROOT)/src/arch/riscv/mdebug_riscv.c \
    $(MODUS_ROOT)/src/arch/cortex-m/mdebug_cm.c \
    $(MODUS_ROOT)/src/arch/cortex-m/fault_cm.c
ifneq ($(filter 1,$(MSHELL_ENABLE) $(MODUS_USE_LOG)),)
MODUS_SRCS_ARCH += $(MODUS_ROOT)/src/arch/debug_transport.c
endif
endif

MODUS_SRCS = $(MODUS_SRCS_CORE) $(MODUS_SRCS_ARCH)
ifeq ($(MSHELL_ENABLE),1)
MODUS_SRCS += $(MODUS_SRCS_DEBUG)
# Architecture commands report through MLOG. Omit them if output is off.
ifeq ($(MODUS_USE_LOG),1)
MODUS_SRCS += $(MODUS_SRCS_ARCH_DEBUG)
endif
else ifeq ($(MODUS_USE_LOG),1)
MODUS_SRCS += $(MODUS_SRCS_TRACE)
endif

# Waveform can be selected independently of shell and logging.
ifeq ($(MWAVEFORM_ENABLE),1)
MODUS_SRCS += $(MODUS_SRCS_WAVE) $(MODUS_SRCS_RTT)
else ifeq ($(MODUS_HOST),0)
ifneq ($(filter 1,$(MSHELL_ENABLE) $(MODUS_USE_LOG)),)
MODUS_SRCS += $(MODUS_SRCS_RTT)
endif
endif
ifeq ($(MSTORAGE_ENABLE),1)
MODUS_SRCS += $(MODUS_SRCS_STORAGE)
endif

# Include paths (fixed)
# ---------------------------------------------------------------------------
MODUS_INCLUDES = \
    -I$(MODUS_ROOT) \
    -I$(MODUS_ROOT)/src \
    -I$(MODUS_ROOT)/src/mdi \
    -I$(MODUS_ROOT)/src/arch \
    -I$(MODUS_ROOT)/src/arch/cortex-m \
    -I$(MODUS_ROOT)/src/arch/riscv

# ---------------------------------------------------------------------------
MODUS_CFLAGS += -DMSHELL_ENABLE=$(MSHELL_ENABLE) \
                -DMWAVEFORM_ENABLE=$(MWAVEFORM_ENABLE) \
                -DMSTORAGE_ENABLE=$(MSTORAGE_ENABLE) \
                -DMODUS_CLASS_CLOCK_ENABLE=$(MODUS_CLASS_CLOCK_ENABLE)

# Log / assert (0 = disabled via negative define)
ifeq ($(MODUS_USE_LOG),0)
MODUS_CFLAGS += -D__NO_USE_LOG__
endif
ifeq ($(MODUS_USE_ASSERT),0)
MODUS_CFLAGS += -D__NO_USE_ASSERT
endif

# Size overrides (only emit if changed from default)
ifneq ($(MWAVEFORM_MAX_CHANNELS),16)
MODUS_CFLAGS += -DMWAVEFORM_MAX_CHANNELS=$(MWAVEFORM_MAX_CHANNELS)
endif
ifneq ($(MWAVEFORM_RTT_BUFFER_SIZE),1024)
MODUS_CFLAGS += -DMWAVEFORM_RTT_BUFFER_SIZE=$(MWAVEFORM_RTT_BUFFER_SIZE)
endif
ifneq ($(MWAVEFORM_FIFO_DEPTH),16)
MODUS_CFLAGS += -DMWAVEFORM_FIFO_DEPTH=$(MWAVEFORM_FIFO_DEPTH)
endif
ifneq ($(MWAVEFORM_DECIMATION),1)
MODUS_CFLAGS += -DMWAVEFORM_DECIMATION=$(MWAVEFORM_DECIMATION)
endif
ifneq ($(MWAVEFORM_BATCH_ENABLE),1)
MODUS_CFLAGS += -DMWAVEFORM_BATCH_ENABLE=$(MWAVEFORM_BATCH_ENABLE)
endif
ifneq ($(MWAVEFORM_BATCH_SIZE),64)
MODUS_CFLAGS += -DMWAVEFORM_BATCH_SIZE=$(MWAVEFORM_BATCH_SIZE)
endif
ifneq ($(MWAVEFORM_BATCH_DEPTH),128)
MODUS_CFLAGS += -DMWAVEFORM_BATCH_DEPTH=$(MWAVEFORM_BATCH_DEPTH)
endif
ifneq ($(MWAVEFORM_BATCH_FLUSH_MS),10)
MODUS_CFLAGS += -DMWAVEFORM_BATCH_FLUSH_MS=$(MWAVEFORM_BATCH_FLUSH_MS)
endif
ifneq ($(MLOG_MASK_DEFAULT),0x1F)
MODUS_CFLAGS += -DMLOG_MASK_DEFAULT=$(MLOG_MASK_DEFAULT)
endif
