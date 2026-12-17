# ------------------------------------------------------ #
# ramcast - Memory Manager Library                       #
# ------------------------------------------------------ #

# Default target: PC library (no KOS toolchain needed)
.DEFAULT_GOAL := pc

# Default directories (overridden by config.mk or command line)
ifeq ($(origin BIN_DIR),undefined)
  BIN_DIR := bin
endif
ifeq ($(origin LIB_DIR),undefined)
  LIB_DIR := lib
endif

# Config (user overrides via config.mk, fallback to example)
-include config.mk
ifeq ($(origin config.mk),undefined)
  -include config.mk.example
endif

# Verbosity
ifeq ($(VERBOSE),1)
  Q :=
else
  Q := @
endif

define print_cmd
  @echo "  $(1)	$(2)"
endef

# KOS toolchain detection
ifdef KOS_BASE
  include $(KOS_BASE)/Makefile.rules
  KOS_AVAILABLE := 1
else
  ifneq ($(MAKECMDGOALS),)
    NON_KOS_GOALS := pc pc32 wrap_pc wrap_pc32 test test_pc test_pc32 test_asan_pc test_wrap_pc demo_pc demo_pc32 \
                     debug_pc debug_pc32 test_debug_pc test_debug_pc32 demo_debug_pc \
                     install_dreamcast install_linux install_linux32 \
                     uninstall_dreamcast uninstall_linux uninstall_linux32 \
                     install_all uninstall_all install uninstall \
                     check clean cleanall config
    ifneq ($(filter $(NON_KOS_GOALS),$(MAKECMDGOALS)),$(MAKECMDGOALS))
      $(warning KOS_BASE not set — HW targets disabled. Use 'make pc' for PC build.)
    endif
  endif
endif

# Directories
BUILD_HW   := $(BUILD_DIR)/hw
BUILD_PC   := $(BUILD_DIR)/pc
BUILD_PC32 := $(BUILD_DIR)/pc32

# Multiplataforma test sources (compile on both DC and PC)
TEST_SRCS := tests/test_ramcast.c \
             tests/test_alignment.c \
             tests/test_islands.c \
             tests/test_stress.c \
             tests/test_bench.c \
             tests/test_erase.c \
             tests/test_external_pressure.c \
             tests/test_stack_config.c \
             tests/test_sq_unaligned.c \
             tests/test_buffers.c

# Dreamcast-only test sources (SQ + KOS-specific, in tests/dreamcast/)
DC_TEST_SRCS := tests/dreamcast/test_sq_bench.c \
                tests/dreamcast/test_sq_stress.c \
                tests/dreamcast/test_kos_coexistence.c \
                tests/dreamcast/test_hw_smoke.c \
                tests/dreamcast/test_hello.c \
                 tests/dreamcast/test_heap_bench.c \
                tests/dreamcast/test_screenonly.c

# PC-only test sources (pthreads; not built for Dreamcast)
PC_ONLY_TEST_SRCS := tests/test_threads.c

# PC-compatible test sources (all multiplataforma tests + PC-only)
PC_TEST_SRCS := $(TEST_SRCS) $(PC_ONLY_TEST_SRCS)

# Library source files - common to all platforms
LIB_C_OBJS_COMMON := src/core.o \
                     src/island.o \
                     src/managed.o \
                     src/stats.o \
                     src/audit.o \
                     src/buffer.o \
                     src/region.o \
                     src/debug_stubs.o \
                     src/platform/dispatch.o

# Platform-specific source files
LIB_C_OBJS_PLATFORM_DC := src/platform/dreamcast/mem.o \
                           src/platform/dreamcast/stats.o \
                           src/platform/dreamcast/sq.o

LIB_C_OBJS_PLATFORM_LINUX := src/platform/linux/mem.o \
                              src/platform/linux/mutex.o \
                              src/platform/linux/stats.o \
                              src/platform/linux/sq.o

# Default to Linux (no KOS needed)
LIB_C_OBJS := $(LIB_C_OBJS_COMMON) $(LIB_C_OBJS_PLATFORM_LINUX)

LIB_ASM_OBJS := src/platform/dreamcast/core.o

# Build mode
ifeq ($(BUILD),debug)
  OPT_CFLAGS := -O0 -g
  NDEBUG_FLAG :=
else
  OPT_CFLAGS := -O2
  NDEBUG_FLAG := -DNDEBUG
endif

# HW variant flags
ifeq ($(USE_SQ),no)
  HW_SQ_FLAG := -URAMCAST_USE_SQ
else
  HW_SQ_FLAG := -DRAMCAST_USE_SQ
endif

ifeq ($(USE_SH4ZAM),no)
  SH4ZAM_FLAG :=
  SH4ZAM_LIB :=
else
  SH4ZAM_FLAG := -DWITH_SH4ZAM
  # Link the kos-ports build from the KOS sysroot. kos-cc's KOS_LDFLAGS
  # already carries -L$(KOS_SYSROOT)/lib, so no -I/-L pointing at SH4ZAM
  # is needed (per upstream guidance); consumers of libramcast_dc.a must
  # also link -lsh4zam.
  SH4ZAM_LIB := -lsh4zam
endif

# Memory logging flag (default: no, for lighter library)
ifeq ($(WITH_MEM_LOGGING),yes)
  MEM_LOG_FLAG := -DWITH_MEM_LOGGING=1
else
  MEM_LOG_FLAG := -DWITH_MEM_LOGGING=0
endif

# Internal universe size in KB (default 8 KB: release needs <3 KB for
# buffer headers; the rest stays with the game).
# Old config.mk files without this var still work via the fallback below.
# Raise to 512+ for debug-companion sessions (tracker needs ~330 KB).
ifeq ($(origin RAMCAST_INTERNAL_KB),undefined)
  RAMCAST_INTERNAL_KB := 8
endif
INTERNAL_FLAG := -DRAMCAST_INTERNAL_KB=$(RAMCAST_INTERNAL_KB)

ALL_CFLAGS   := -I$(INC_DIR) $(KOS_CFLAGS) $(CUSTOM_CFLAGS) $(MEM_LOG_FLAG) $(INTERNAL_FLAG)
HW_CFLAGS    := $(ALL_CFLAGS) -DPLATFORM_DREAMCAST $(HW_SQ_FLAG) $(SH4ZAM_FLAG) $(OPT_CFLAGS) $(NDEBUG_FLAG)
# Tests use assert() for validation: keep assertions enabled even though
# the release library itself is compiled with -DNDEBUG.
TEST_CFLAGS  := $(filter-out -DNDEBUG,$(HW_CFLAGS))
ALL_LDFLAGS  := $(KOS_LDFLAGS)
ALL_LIBS     := $(CUSTOM_LIBS) $(KOS_LIBS)

# PC compilation
PC_CFLAGS   := -I$(INC_DIR) -DPLATFORM_LINUX $(MEM_LOG_FLAG) $(INTERNAL_FLAG) $(OPT_CFLAGS) $(NDEBUG_FLAG) -Wall
PC_TEST_CFLAGS := $(filter-out -DNDEBUG,$(PC_CFLAGS))
PC_LDFLAGS  := -pthread -L$(LIB_DIR) -lramcast_pc

# PC 32-bit compilation (x86, -m32)
PC32_CFLAGS   := -I$(INC_DIR) -DPLATFORM_LINUX $(MEM_LOG_FLAG) $(INTERNAL_FLAG) $(OPT_CFLAGS) $(NDEBUG_FLAG) -Wall -m32
PC32_TEST_CFLAGS := $(filter-out -DNDEBUG,$(PC32_CFLAGS))
PC32_LDFLAGS  := -m32 -pthread -L$(LIB_DIR) -lramcast_pc32

# SH4ZAM is linked, not embedded: libsh4zam.a (kos-ports, installed into
# $(KOS_SYSROOT)/lib) already contains shz_mem_sh4.s.obj, the only SH4ZAM
# assembly ramcast needs. The pre-sysroot kos-ports layout
# ($(KOS_PORTS)/sh4zam/dist/...) no longer exists.

# Objects
# HW build: common + DC platform + ASM
OBJS_HW    := $(addprefix $(BUILD_HW)/,$(LIB_C_OBJS_COMMON)) \
              $(addprefix $(BUILD_HW)/,$(LIB_C_OBJS_PLATFORM_DC)) \
              $(addprefix $(BUILD_HW)/,$(LIB_ASM_OBJS))
# PC builds: common + Linux platform
OBJS_PC    := $(addprefix $(BUILD_PC)/,$(LIB_C_OBJS_COMMON)) $(addprefix $(BUILD_PC)/,$(LIB_C_OBJS_PLATFORM_LINUX))
OBJS_PC32  := $(addprefix $(BUILD_PC32)/,$(LIB_C_OBJS_COMMON)) $(addprefix $(BUILD_PC32)/,$(LIB_C_OBJS_PLATFORM_LINUX))
TARGET_HW  := $(LIB_DIR)/libramcast_dc.a
TARGET_PC  := $(LIB_DIR)/libramcast_pc.a
TARGET_PC32 := $(LIB_DIR)/libramcast_pc32.a

# Debug library sources
DEBUG_OBJS := src/debug/debug.o \
              src/debug/log.o \
              src/debug/canary.o \
              src/debug/track.o \
              src/debug/crash.o \
              src/debug/guard.o \
              src/debug/snapshot.o

DEBUG_OBJS_PC   := $(addprefix $(BUILD_PC)/,$(DEBUG_OBJS))
DEBUG_OBJS_PC32 := $(addprefix $(BUILD_PC32)/,$(DEBUG_OBJS))
DEBUG_OBJS_HW   := $(addprefix $(BUILD_HW)/,$(DEBUG_OBJS))

TARGET_DEBUG_PC   := $(LIB_DIR)/libramcast_debug_pc.a
TARGET_DEBUG_PC32 := $(LIB_DIR)/libramcast_debug_pc32.a
TARGET_DEBUG_DC   := $(LIB_DIR)/libramcast_debug_dc.a

# Optional linker --wrap interceptors (third-party malloc/free routing).
# Separate libs so the base lib never forces wrapped mode (Valgrind/ASAN
# builds simply don't link these). Link with -Wl,--wrap=malloc,free,
# calloc,realloc,memalign (see include/ramcast/wrap.h).
WRAP_SRC := src/wrap/ramcast_wrap.c
WRAP_OBJS_PC   := $(addprefix $(BUILD_PC)/,$(WRAP_SRC:.c=.o))
WRAP_OBJS_PC32 := $(addprefix $(BUILD_PC32)/,$(WRAP_SRC:.c=.o))
WRAP_OBJS_HW   := $(addprefix $(BUILD_HW)/,$(WRAP_SRC:.c=.o))
TARGET_WRAP_PC   := $(LIB_DIR)/libramcast_wrap_pc.a
TARGET_WRAP_PC32 := $(LIB_DIR)/libramcast_wrap_pc32.a
TARGET_WRAP_DC   := $(LIB_DIR)/libramcast_wrap_dc.a
WRAP_LDFLAGS := -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=memalign

# ------------------------------------------------------ #
# Default                                                 #
# ------------------------------------------------------ #
ifeq ($(KOS_AVAILABLE),1)
all: $(TARGET_HW) test example
else
all: pc
endif

# ------------------------------------------------------ #
# HW (Dreamcast) — C rules                               #
# ------------------------------------------------------ #
ifdef KOS_AVAILABLE
$(BUILD_HW)/%.o: %.c
	$(call print_cmd,CC[HW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(HW_CFLAGS) -MMD -MP -o $@ $<

$(BUILD_HW)/%.o: %.S
	$(call print_cmd,AS[HW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(HW_CFLAGS) -x assembler-with-cpp -MMD -MP -o $@ $<

$(TARGET_HW): $(OBJS_HW)
	$(call print_cmd,AR[HW],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_AR) rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)$(KOS_STRIP) -g $@
endif

# ------------------------------------------------------ #
# PC — C rules (no ASM, gcc)                             #
# ------------------------------------------------------ #
$(BUILD_PC)/%.o: %.c
	$(call print_cmd,CC[PC],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc -c $(PC_CFLAGS) -MMD -MP -o $@ $<

$(TARGET_PC): $(OBJS_PC)
	$(call print_cmd,AR[PC],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)strip -g $@

pc: $(TARGET_PC) $(TARGET_WRAP_PC)

# ------------------------------------------------------ #
# PC 32-bit — C rules (x86, -m32)                       #
# ------------------------------------------------------ #
$(BUILD_PC32)/%.o: %.c
	$(call print_cmd,CC[PC32],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc -c $(PC32_CFLAGS) -MMD -MP -o $@ $<

$(TARGET_PC32): $(OBJS_PC32)
	$(call print_cmd,AR[PC32],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)strip -g $@

pc32: $(TARGET_PC32) $(TARGET_WRAP_PC32)

# ------------------------------------------------------ #
# Wrap Library (optional --wrap interceptors)             #
# ------------------------------------------------------ #
# Generic pattern rules above already compile
# build/*/src/wrap/ramcast_wrap.o; just archive per platform.
$(TARGET_WRAP_PC): $(WRAP_OBJS_PC)
	$(call print_cmd,AR[PC_WRAP],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^
	$(Q)strip -g $@

$(TARGET_WRAP_PC32): $(WRAP_OBJS_PC32)
	$(call print_cmd,AR[PC32_WRAP],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^
	$(Q)strip -g $@

wrap_pc: $(TARGET_WRAP_PC)

wrap_pc32: $(TARGET_WRAP_PC32)

# ------------------------------------------------------ #
# Debug Library (PC) — always logging ON                  #
# ------------------------------------------------------ #
DEBUG_PC_CFLAGS := $(subst -DWITH_MEM_LOGGING=0,-DWITH_MEM_LOGGING=1,$(PC_CFLAGS))

$(BUILD_PC)/src/debug/%.o: src/debug/%.c
	$(call print_cmd,CC[DBG],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc -c $(DEBUG_PC_CFLAGS) -MMD -MP -o $@ $<

$(TARGET_DEBUG_PC): $(DEBUG_OBJS_PC)
	$(call print_cmd,AR[PC_DBG],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)strip -g $@

debug_pc: $(TARGET_PC) $(TARGET_WRAP_PC) $(TARGET_DEBUG_PC)

# ------------------------------------------------------ #
# Debug Library (PC 32-bit)                               #
# ------------------------------------------------------ #
DEBUG_PC32_CFLAGS := $(subst -DWITH_MEM_LOGGING=0,-DWITH_MEM_LOGGING=1,$(PC32_CFLAGS))

$(BUILD_PC32)/src/debug/%.o: src/debug/%.c
	$(call print_cmd,CC[DBG32],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc -c $(DEBUG_PC32_CFLAGS) -MMD -MP -o $@ $<

$(TARGET_DEBUG_PC32): $(DEBUG_OBJS_PC32)
	$(call print_cmd,AR[PC32_DBG],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)strip -g $@

debug_pc32: $(TARGET_PC32) $(TARGET_WRAP_PC32) $(TARGET_DEBUG_PC32)

ifdef KOS_AVAILABLE
dc: $(TARGET_HW) $(TARGET_WRAP_DC)
endif

# ------------------------------------------------------ #
# DC Debug Library                                        #
# ------------------------------------------------------ #
ifdef KOS_AVAILABLE
DEBUG_HW_CFLAGS := $(subst -DWITH_MEM_LOGGING=0,-DWITH_MEM_LOGGING=1,$(HW_CFLAGS))

$(BUILD_HW)/src/debug/%.o: src/debug/%.c
	$(call print_cmd,CC[DBG_DC],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(DEBUG_HW_CFLAGS) -MMD -MP -o $@ $<

$(TARGET_DEBUG_DC): $(DEBUG_OBJS_HW)
	$(call print_cmd,AR[DC_DBG],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_AR) rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)$(KOS_STRIP) -g $@

$(TARGET_WRAP_DC): $(WRAP_OBJS_HW)
	$(call print_cmd,AR[DC_WRAP],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_AR) rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)$(KOS_STRIP) -g $@

debug_dc: $(TARGET_HW) $(TARGET_WRAP_DC) $(TARGET_DEBUG_DC)

wrap_dc: $(TARGET_WRAP_DC)
endif

# ------------------------------------------------------ #
# DC Tests & Demo                                         #
# ------------------------------------------------------ #
ifdef KOS_AVAILABLE
TEST_BINS_FLAT := $(patsubst tests/%.c,$(BIN_DIR)/dreamcast/%.elf,$(TEST_SRCS))
TEST_BINS_DCONLY := $(patsubst tests/dreamcast/%.c,$(BIN_DIR)/dreamcast/%.elf,$(DC_TEST_SRCS))
TEST_BINS := $(TEST_BINS_FLAT) $(TEST_BINS_DCONLY)
TARGET_EXAMPLE := $(BIN_DIR)/dreamcast/demo.elf
# NOTE: keep these above their use (immediate expansion).
TEST_BIN_ONLY := $(TEST_BINS:.elf=.bin)
DEMO_BIN := $(TARGET_EXAMPLE:.elf=.bin)

test: $(TARGET_HW) $(TEST_BINS) $(TEST_BIN_ONLY)

# Multiplatform tests: tests/F.c -> $(BUILD_DIR)/tests/F.o -> bin/dreamcast/F.elf
$(TEST_BINS_FLAT): $(BIN_DIR)/dreamcast/%.elf: $(BUILD_DIR)/tests/%.o $(TARGET_HW)
	$(call print_cmd,LD[TEST],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_HW) $(SH4ZAM_LIB) -lkosfat $(ALL_LIBS)

# Dreamcast-only tests: tests/dreamcast/G.c -> $(BUILD_DIR)/tests/dreamcast/G.o
$(TEST_BINS_DCONLY): $(BIN_DIR)/dreamcast/%.elf: $(BUILD_DIR)/tests/dreamcast/%.o $(TARGET_HW)
	$(call print_cmd,LD[TEST],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_HW) $(SH4ZAM_LIB) -lkosfat $(ALL_LIBS)

$(BUILD_DIR)/tests/%.o: tests/%.c
	$(call print_cmd,CC[TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(ALL_CFLAGS) $(TEST_CFLAGS) -MMD -MP -o $@ $<

example: $(TARGET_EXAMPLE) $(DEMO_BIN)

$(TARGET_EXAMPLE): $(TARGET_HW) $(BUILD_DIR)/examples/demo.o
	$(call print_cmd,LD[EX],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $(BUILD_DIR)/examples/demo.o $(TARGET_HW) $(SH4ZAM_LIB) $(ALL_LIBS)

$(BUILD_DIR)/examples/%.o: examples/%.c
	$(call print_cmd,CC[EX],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(ALL_CFLAGS) $(TEST_CFLAGS) -MMD -MP -o $@ $<

# Raw binaries for Dreamshell filemanager (.bin -> exec -b -> arch_exec
# takeover). The .elf in-process exec path is fragile (live OS underneath:
# stdout may block, video re-init can hang, and the RAM audit starves
# resident threads); .bin boots like the emulator. Built as part of the
# normal test/example flow so the SD always has fresh binaries.
# (TEST_BIN_ONLY/DEMO_BIN are defined above, next to TEST_BINS.)

test-bin: $(TARGET_HW) $(TEST_BIN_ONLY) $(DEMO_BIN)

$(BIN_DIR)/dreamcast/%.bin: $(BIN_DIR)/dreamcast/%.elf
	$(call print_cmd,OBJCOPY,$@)
	$(Q)$(KOS_OBJCOPY) -O binary $< $@
endif

# ------------------------------------------------------ #
# PC Tests                                                #
# ------------------------------------------------------ #
PC_TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/linux/%_pc,$(PC_TEST_SRCS))

test_pc: $(TARGET_PC) $(PC_TEST_BINS)
	@echo "====> Running PC tests..."
	$(Q)fail=0; for bin in $(PC_TEST_BINS); do \
		echo "  [RUN] $$bin"; \
		timeout 5 stdbuf -oL -eL "$$bin" 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [FAIL] $$bin (timeout: PC tests must exit)"; fail=1; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] $$bin"; \
		else \
			echo "  [FAIL] $$bin (exit $$rc)"; fail=1; \
		fi; \
	done; exit $$fail

$(BIN_DIR)/linux/%_pc: tests/%.c $(TARGET_PC)
	$(call print_cmd,CC[PC_TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC_TEST_CFLAGS) -o $@ $< $(PC_LDFLAGS)

# ------------------------------------------------------ #
# PC 32-bit Tests                                         #
# ------------------------------------------------------ #
PC32_TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/linux32/%_pc32,$(PC_TEST_SRCS))

test_pc32: $(TARGET_PC32) $(PC32_TEST_BINS)
	@echo "====> Running PC 32-bit tests..."
	$(Q)fail=0; for bin in $(PC32_TEST_BINS); do \
		echo "  [RUN] $$bin"; \
		timeout 5 stdbuf -oL -eL "$$bin" 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [FAIL] $$bin (timeout: PC tests must exit)"; fail=1; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] $$bin"; \
		else \
			echo "  [FAIL] $$bin (exit $$rc)"; fail=1; \
		fi; \
	done; exit $$fail

$(BIN_DIR)/linux32/%_pc32: tests/%.c $(TARGET_PC32)
	$(call print_cmd,CC[PC32_TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC32_TEST_CFLAGS) -o $@ $< $(PC32_LDFLAGS)

# ------------------------------------------------------ #
# ASan/UBSan Tests (PC, sources linked directly)          #
# ------------------------------------------------------ #
ASAN_LIB_SRCS := src/core.c src/island.c src/managed.c src/stats.c \
                 src/audit.c src/buffer.c src/region.c src/debug_stubs.c \
                 src/platform/dispatch.c src/platform/linux/mem.c \
                 src/platform/linux/mutex.c src/platform/linux/stats.c \
                 src/platform/linux/sq.c
ASAN_DEBUG_SRCS := $(ASAN_LIB_SRCS) src/debug/debug.c src/debug/log.c \
                 src/debug/canary.c src/debug/track.c src/debug/crash.c \
                 src/debug/guard.c src/debug/snapshot.c
ASAN_CFLAGS := -I$(INC_DIR) -DPLATFORM_LINUX -DWITH_MEM_LOGGING=0 -g -O1 \
               -fsanitize=address,undefined -fno-sanitize-recover=all

test_asan_pc:
	@echo "====> Running ASan/UBSan PC tests..."
	$(Q)mkdir -p $(BIN_DIR)/linux
	$(Q)for f in $(PC_TEST_SRCS); do \
		n=$$(basename $$f .c); \
		echo "  [RUN] $$n (asan)"; \
		gcc $(ASAN_CFLAGS) -DRAMCAST_INTERNAL_KB=$(RAMCAST_INTERNAL_KB) \
			-o $(BIN_DIR)/linux/$${n}_asan $$f $(ASAN_LIB_SRCS) -pthread || exit 1; \
		timeout 20 $(BIN_DIR)/linux/$${n}_asan > /dev/null 2>&1 || { echo "  [FAIL] $$n (asan, exit $$?)"; exit 1; }; \
		echo "  [PASS] $$n (asan)"; \
	done
	$(Q)echo "  [RUN] test_debug (asan)"
	$(Q)gcc $(ASAN_CFLAGS) -DRAMCAST_INTERNAL_KB=512 \
		-o $(BIN_DIR)/linux/test_debug_asan tests/test_debug.c $(ASAN_DEBUG_SRCS) -pthread || exit 1
	$(Q)timeout 20 $(BIN_DIR)/linux/test_debug_asan > /dev/null 2>&1 || { echo "  [FAIL] test_debug (asan)"; exit 1; }
	$(Q)echo "  [PASS] test_debug (asan)"

# ------------------------------------------------------ #
# Wrap Interceptor Test (PC, linked with --wrap)          #
# ------------------------------------------------------ #
WRAP_TEST_BIN := $(BIN_DIR)/linux/test_wrap_pc

test_wrap_pc: $(TARGET_PC) $(TARGET_WRAP_PC)
	@echo "====> Building + running wrap test..."
	$(Q)mkdir -p $(dir $(WRAP_TEST_BIN))
	$(Q)gcc $(PC_TEST_CFLAGS) -o $(WRAP_TEST_BIN) tests/test_wrap.c \
		-L$(LIB_DIR) -lramcast_wrap_pc -lramcast_pc -pthread $(WRAP_LDFLAGS)
	$(Q)$(WRAP_TEST_BIN)

# ------------------------------------------------------ #
# PC Debug Tests                                           #
# ------------------------------------------------------ #
DEBUG_PC_LDFLAGS := -Wl,--whole-archive -L$(LIB_DIR) -lramcast_debug_pc -Wl,--no-whole-archive -L$(LIB_DIR) -lramcast_pc -pthread

test_debug_pc: $(TARGET_DEBUG_PC) $(TARGET_PC)
	@echo "====> Running PC debug tests..."
	$(Q)mkdir -p $(BIN_DIR)/linux
	$(Q)gcc $(PC_TEST_CFLAGS) -o $(BIN_DIR)/linux/test_debug_pc tests/test_debug.c $(DEBUG_PC_LDFLAGS)
	$(Q)echo "  [RUN] $(BIN_DIR)/linux/test_debug_pc"
	$(Q)timeout 5 stdbuf -oL -eL $(BIN_DIR)/linux/test_debug_pc 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [FAIL] test_debug_pc (timeout: PC tests must exit)"; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] test_debug_pc"; \
		else \
			echo "  [FAIL] test_debug_pc (exit $$rc)"; \
		fi; [ $$rc -eq 0 ]

DEBUG_PC32_LDFLAGS := -m32 -Wl,--whole-archive -L$(LIB_DIR) -lramcast_debug_pc32 -Wl,--no-whole-archive -L$(LIB_DIR) -lramcast_pc32 -pthread

test_debug_pc32: $(TARGET_DEBUG_PC32) $(TARGET_PC32)
	@echo "====> Running PC 32-bit debug tests..."
	$(Q)mkdir -p $(BIN_DIR)/linux32
	$(Q)gcc $(PC32_TEST_CFLAGS) -o $(BIN_DIR)/linux32/test_debug_pc32 tests/test_debug.c $(DEBUG_PC32_LDFLAGS)
	$(Q)echo "  [RUN] $(BIN_DIR)/linux32/test_debug_pc32"
	$(Q)timeout 5 stdbuf -oL -eL $(BIN_DIR)/linux32/test_debug_pc32 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [FAIL] test_debug_pc32 (timeout: PC tests must exit)"; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] test_debug_pc32"; \
		else \
			echo "  [FAIL] test_debug_pc32 (exit $$rc)"; \
		fi; [ $$rc -eq 0 ]

# ------------------------------------------------------ #
# PC Demo                                                 #
# ------------------------------------------------------ #
DEMO_PC := $(BIN_DIR)/linux/demo_pc

demo_pc: $(TARGET_PC) $(DEMO_PC)
	@echo "====> Running PC demo..."
	$(Q)$(DEMO_PC)

$(DEMO_PC): examples/demo.c $(TARGET_PC)
	$(call print_cmd,CC[PC_DEMO],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< $(PC_LDFLAGS)

# ------------------------------------------------------ #
# PC 32-bit Demo                                          #
# ------------------------------------------------------ #
DEMO_PC32 := $(BIN_DIR)/linux32/demo_pc32

demo_pc32: $(TARGET_PC32) $(DEMO_PC32)
	@echo "====> Running PC 32-bit demo..."
	$(Q)$(DEMO_PC32)

$(DEMO_PC32): examples/demo.c $(TARGET_PC32)
	$(call print_cmd,CC[PC32_DEMO],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC32_CFLAGS) -o $@ $< $(PC32_LDFLAGS)

# ------------------------------------------------------ #
# Install / Uninstall                                     #
# ------------------------------------------------------ #
ifdef KOS_AVAILABLE

# Dreamcast install prefix. Modern KOS (>= 2.2.3) installs ports into the
# sysroot ($(KOS_SYSROOT), exported by environ.sh): KOS_INC_PATHS carries
# -isystem $(KOS_SYSROOT)/include and KOS_LIB_PATHS carries
# -L$(KOS_SYSROOT)/lib, so consumers find <ramcast/ramcast.h> and
# -lramcast_dc with no extra -I/-L. Pre-2.2.3 KOS (no KOS_SYSROOT) falls
# back to the old addons tree. Override DC_INSTALL_*_DIR to relocate.
ifneq ($(KOS_SYSROOT),)
  DC_INSTALL_LIB_DIR ?= $(KOS_SYSROOT)/lib
  DC_INSTALL_INC_DIR ?= $(KOS_SYSROOT)/include
else
  DC_INSTALL_LIB_DIR ?= $(KOS_BASE)/addons/lib/dreamcast
  DC_INSTALL_INC_DIR ?= $(KOS_BASE)/addons/include
endif
# Legacy pre-sysroot location. uninstall_dreamcast also removes copies
# there so migrating from an old addons install leaves nothing stale.
DC_LEGACY_LIB_DIR := $(KOS_BASE)/addons/lib/dreamcast
DC_LEGACY_INC_DIR := $(KOS_BASE)/addons/include

install_dreamcast: $(TARGET_HW) $(TARGET_WRAP_DC)
	@echo "====> Installing ramcast (Dreamcast) to $(DC_INSTALL_LIB_DIR)..."
	$(Q)mkdir -p $(DC_INSTALL_LIB_DIR)
	$(Q)mkdir -p $(DC_INSTALL_INC_DIR)/ramcast
	$(Q)cp -r $(INC_DIR)/ramcast/. $(DC_INSTALL_INC_DIR)/ramcast/
	$(Q)cp $(TARGET_HW) $(DC_INSTALL_LIB_DIR)/
	$(Q)if [ -f $(TARGET_WRAP_DC) ]; then \
		cp $(TARGET_WRAP_DC) $(DC_INSTALL_LIB_DIR)/; \
		echo "  + wrap lib installed"; \
	fi
	$(Q)if [ -f $(TARGET_DEBUG_DC) ]; then \
		cp $(TARGET_DEBUG_DC) $(DC_INSTALL_LIB_DIR)/; \
		echo "  + debug lib installed"; \
	fi
	@echo "Installed! Library + full header tree (public + internal)."

uninstall_dreamcast:
	@echo "====> Uninstalling ramcast (Dreamcast) from $(DC_INSTALL_LIB_DIR)..."
	$(Q)rm -f $(DC_INSTALL_LIB_DIR)/libramcast_dc.a
	$(Q)rm -f $(DC_INSTALL_LIB_DIR)/libramcast_wrap_dc.a
	$(Q)rm -f $(DC_INSTALL_LIB_DIR)/libramcast_debug_dc.a
	$(Q)rm -rf $(DC_INSTALL_INC_DIR)/ramcast
	$(Q)rm -f $(DC_LEGACY_LIB_DIR)/libramcast_dc.a
	$(Q)rm -f $(DC_LEGACY_LIB_DIR)/libramcast_wrap_dc.a
	$(Q)rm -f $(DC_LEGACY_LIB_DIR)/libramcast_debug_dc.a
	$(Q)rm -rf $(DC_LEGACY_INC_DIR)/ramcast
	@echo "Uninstalled! Library + header tree removed."

else

install_dreamcast:
	@echo "KOS toolchain not available (KOS_BASE not set)."
	@echo "Host: source <kos>/environ.sh, then make install_dreamcast"
	@echo "Container: ./ramcast install-dreamcast (needs running 'KOSAIO' container)"
	@exit 1

uninstall_dreamcast:
	@echo "KOS toolchain not available (KOS_BASE not set, nothing to remove)."

endif

# PC system-wide installation (inside container)
INSTALL_PC_LIB_DIR ?= /usr/local/lib
INSTALL_PC_INC_DIR ?= /usr/local/include

install_linux: $(TARGET_PC) $(TARGET_WRAP_PC)
	@echo "====> Installing ramcast (Linux 64-bit) to $(INSTALL_PC_LIB_DIR)..."
	$(Q)mkdir -p $(INSTALL_PC_LIB_DIR) $(INSTALL_PC_INC_DIR)/ramcast
	$(Q)cp $(TARGET_PC) $(INSTALL_PC_LIB_DIR)/libramcast_pc.a
	$(Q)if [ -f $(TARGET_WRAP_PC) ]; then \
		cp $(TARGET_WRAP_PC) $(INSTALL_PC_LIB_DIR)/; \
		echo "  + wrap lib installed"; \
	fi
	$(Q)if [ -f $(TARGET_DEBUG_PC) ]; then \
		cp $(TARGET_DEBUG_PC) $(INSTALL_PC_LIB_DIR)/; \
		echo "  + debug lib installed"; \
	fi
	$(Q)cp -r $(INC_DIR)/ramcast/. $(INSTALL_PC_INC_DIR)/ramcast/
	@echo "Installed! Library + full header tree (public + internal)."

uninstall_linux:
	@echo "====> Uninstalling ramcast (Linux 64-bit) from $(INSTALL_PC_LIB_DIR)..."
	@echo "  Note: Headers are shared with 32-bit. Use 'uninstall_all' to remove everything."
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast_pc.a
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast_wrap_pc.a
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast_debug_pc.a
	@echo "Removed library. (Headers still in place.)"

install_linux32: $(TARGET_PC32) $(TARGET_WRAP_PC32)
	@echo "====> Installing ramcast (Linux 32-bit) to $(INSTALL_PC_LIB_DIR)..."
	$(Q)mkdir -p $(INSTALL_PC_LIB_DIR) $(INSTALL_PC_INC_DIR)/ramcast
	$(Q)cp $(TARGET_PC32) $(INSTALL_PC_LIB_DIR)/libramcast_pc32.a
	$(Q)if [ -f $(TARGET_WRAP_PC32) ]; then \
		cp $(TARGET_WRAP_PC32) $(INSTALL_PC_LIB_DIR)/; \
		echo "  + wrap lib installed"; \
	fi
	$(Q)if [ -f $(TARGET_DEBUG_PC32) ]; then \
		cp $(TARGET_DEBUG_PC32) $(INSTALL_PC_LIB_DIR)/; \
		echo "  + debug lib installed"; \
	fi
	$(Q)cp -r $(INC_DIR)/ramcast/. $(INSTALL_PC_INC_DIR)/ramcast/
	@echo "Installed! Library + full header tree (public + internal)."

uninstall_linux32:
	@echo "====> Uninstalling ramcast (Linux 32-bit) from $(INSTALL_PC_LIB_DIR)..."
	@echo "  Note: Headers are shared with 64-bit. Use 'uninstall_all' to remove everything."
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast_pc32.a
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast_wrap_pc32.a
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast_debug_pc32.a
	@echo "Removed library. (Headers still in place.)"

install_all: install_dreamcast install_linux install_linux32

uninstall_all: uninstall_dreamcast uninstall_linux uninstall_linux32
	$(Q)rm -rf $(INSTALL_PC_INC_DIR)/ramcast
	@echo "Linux headers removed."

install: install_all

uninstall: uninstall_all

# ------------------------------------------------------ #
# Utility                                                 #
# ------------------------------------------------------ #
check:
	@echo "====> Checking required tools..."
	$(Q)tools/check_reqs.sh $(or $(filter dreamcast pc pc32 all,$(firstword $(MAKECMDGOALS))),all)

config:
	@echo "=== ramcast Configuration ==="
	@echo "BUILD:          $(BUILD)"
	@echo "USE_SH4ZAM:     $(USE_SH4ZAM)"
	@echo "WITH_MEM_LOG:   $(WITH_MEM_LOGGING)"
	@echo "INTERNAL_KB:    $(RAMCAST_INTERNAL_KB) (512+ needed for debug tracker)"
	@echo "BUILD_DIR:      $(BUILD_DIR)"
	@echo "BIN_DIR:        $(BIN_DIR)"
	@echo "INC_DIR:        $(INC_DIR)"
	@echo "KOS_BASE:       $(KOS_BASE)"
	@echo "KOS_SYSROOT:    $(or $(KOS_SYSROOT),<unset - addons fallback>)"
	@echo ""
	@echo "Debug targets:"
	@echo "  make debug_pc      - Build ramcast + debug lib (64-bit)"
	@echo "  make debug_pc32    - Build ramcast + debug lib (32-bit)"
	@echo "  make debug_dc      - Build ramcast + debug lib (Dreamcast, needs KOS)"
	@echo "  make test_debug_pc - Build + run debug tests (64-bit)"

clean:
	@echo "====> Cleaning..."
	$(Q)rm -rf $(BUILD_DIR) $(BIN_DIR) $(LIB_DIR)
	$(Q)rm -f *.elf *.bin *.a

cleanall: clean
	$(Q)find . -name "*.d" -delete
	@echo "Deep clean done."

-include $(BUILD_DIR)/*.d
-include $(BUILD_DIR)/*/*.d
-include $(BUILD_DIR)/*/*/*.d
-include $(BUILD_DIR)/*/*/*/*.d
# NOTE: make does not expand ** recursively, so every depth needs its own
# line. Without these, header-only changes (e.g. tests/dreamcast/screen.h)
# silently skip recompiling dependents (stale binaries on the SD card).

.PHONY: all pc pc32 wrap_pc wrap_pc32 test test-bin test_pc test_pc32 test_asan_pc test_wrap_pc example demo_pc demo_pc32 install install_dreamcast install_linux install_linux32 install_all uninstall uninstall_dreamcast uninstall_linux uninstall_linux32 uninstall_all check config clean cleanall debug_pc debug_pc32 debug_dc test_debug_pc test_debug_pc32
