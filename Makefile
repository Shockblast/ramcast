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
    NON_KOS_GOALS := pc pc32 wrap_pc wrap_pc32 test test_pc test_pc32 test_wrap_pc demo_pc demo_pc32 \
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
                tests/dreamcast/test_screenonly.c

# PC-compatible test sources (all multiplataforma tests)
PC_TEST_SRCS := $(TEST_SRCS)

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
else
  OPT_CFLAGS := -O2
endif

# HW variant flags
ifeq ($(USE_SQ),no)
  HW_SQ_FLAG := -URAMCAST_USE_SQ
else
  HW_SQ_FLAG := -DRAMCAST_USE_SQ
endif

ifeq ($(USE_SH4ZAM),no)
  SH4ZAM_FLAG :=
else
  SH4ZAM_FLAG := -DWITH_SH4ZAM
endif

# Memory logging flag (default: no, for lighter library)
ifeq ($(WITH_MEM_LOGGING),yes)
  MEM_LOG_FLAG := -DWITH_MEM_LOGGING=1
else
  MEM_LOG_FLAG := -DWITH_MEM_LOGGING=0
endif

# Internal universe size in KB (default 32 KB: release needs <3 KB for
# buffer headers; the rest stays with the game).
# Old config.mk files without this var still work via the fallback below.
# Raise to 512+ for debug-companion sessions (tracker needs ~330 KB).
ifeq ($(origin RAMCAST_INTERNAL_KB),undefined)
  RAMCAST_INTERNAL_KB := 32
endif
INTERNAL_FLAG := -DRAMCAST_INTERNAL_KB=$(RAMCAST_INTERNAL_KB)

ALL_CFLAGS   := -I$(INC_DIR) $(KOS_CFLAGS) $(CUSTOM_CFLAGS) $(MEM_LOG_FLAG) $(INTERNAL_FLAG)
HW_CFLAGS    := $(ALL_CFLAGS) -DPLATFORM_DREAMCAST $(HW_SQ_FLAG) $(SH4ZAM_FLAG) $(OPT_CFLAGS)
TEST_CFLAGS  := $(HW_CFLAGS)
ALL_LDFLAGS  := $(KOS_LDFLAGS)
ALL_LIBS     := $(CUSTOM_LIBS) $(KOS_LIBS)

# PC compilation
PC_CFLAGS   := -I$(INC_DIR) -DPLATFORM_LINUX $(MEM_LOG_FLAG) $(INTERNAL_FLAG) $(OPT_CFLAGS) -Wall
PC_LDFLAGS  := -pthread -L$(LIB_DIR) -lramcast_pc

# PC 32-bit compilation (x86, -m32)
PC32_CFLAGS   := -I$(INC_DIR) -DPLATFORM_LINUX $(MEM_LOG_FLAG) $(INTERNAL_FLAG) $(OPT_CFLAGS) -Wall -m32
PC32_LDFLAGS  := -m32 -pthread -L$(LIB_DIR) -lramcast_pc32

# SH4ZAM assembly object (HW only)
SH4ZAM_ASM_SRC := $(KOS_PORTS)/sh4zam/dist/sh4zam-/source/sh4/shz_mem_sh4.s
ifeq ($(USE_SH4ZAM),no)
  SH4ZAM_ASM_OBJ :=
else
  SH4ZAM_ASM_OBJ := $(BUILD_HW)/shz_mem_sh4.o
endif

# Objects
# HW build: common + DC platform + ASM
OBJS_HW    := $(addprefix $(BUILD_HW)/,$(LIB_C_OBJS_COMMON)) \
              $(addprefix $(BUILD_HW)/,$(LIB_C_OBJS_PLATFORM_DC)) \
              $(addprefix $(BUILD_HW)/,$(LIB_ASM_OBJS)) \
              $(SH4ZAM_ASM_OBJ)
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
              src/debug/snapshot.o \
              src/debug/ipc.o
ifeq ($(DEBUG_IPC),no)
  DEBUG_OBJS := $(filter-out src/debug/ipc.o,$(DEBUG_OBJS))
endif

DEBUG_OBJS_PC   := $(addprefix $(BUILD_PC)/,$(DEBUG_OBJS))
DEBUG_OBJS_PC32 := $(addprefix $(BUILD_PC32)/,$(DEBUG_OBJS))
# IPC server (RAMView) is host-only (Linux: af_unix/TCP, pthread, poll) and
# cannot compile under KOS. Exclude it from the Dreamcast debug lib; on DC the
# weak stubs in debug_stubs.c keep the IPC hooks as no-ops.
DEBUG_OBJS_HW   := $(addprefix $(BUILD_HW)/,$(filter-out src/debug/ipc.o,$(DEBUG_OBJS)))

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

# SH4ZAM assembly (plain .s, no CPP)
$(SH4ZAM_ASM_OBJ): $(SH4ZAM_ASM_SRC)
	$(call print_cmd,AS[HW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(HW_CFLAGS) -o $@ $<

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
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_HW) $(ALL_LIBS)

# Dreamcast-only tests: tests/dreamcast/G.c -> $(BUILD_DIR)/tests/dreamcast/G.o
$(TEST_BINS_DCONLY): $(BIN_DIR)/dreamcast/%.elf: $(BUILD_DIR)/tests/dreamcast/%.o $(TARGET_HW)
	$(call print_cmd,LD[TEST],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_HW) $(ALL_LIBS)

$(BUILD_DIR)/tests/%.o: tests/%.c
	$(call print_cmd,CC[TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(ALL_CFLAGS) $(TEST_CFLAGS) -MMD -MP -o $@ $<

example: $(TARGET_EXAMPLE) $(DEMO_BIN)

$(TARGET_EXAMPLE): $(TARGET_HW) $(BUILD_DIR)/examples/demo.o
	$(call print_cmd,LD[EX],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $(BUILD_DIR)/examples/demo.o $(TARGET_HW) $(ALL_LIBS)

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
	$(Q)for bin in $(PC_TEST_BINS); do \
		echo "  [RUN] $$bin"; \
		timeout 5 stdbuf -oL -eL "$$bin" 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [PASS] $$bin (infinite loop = test complete)"; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] $$bin"; \
		else \
			echo "  [FAIL] $$bin (exit $$rc)"; \
		fi; \
	done

$(BIN_DIR)/linux/%_pc: tests/%.c $(TARGET_PC)
	$(call print_cmd,CC[PC_TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< $(PC_LDFLAGS)

# ------------------------------------------------------ #
# PC 32-bit Tests                                         #
# ------------------------------------------------------ #
PC32_TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/linux32/%_pc32,$(PC_TEST_SRCS))

test_pc32: $(TARGET_PC32) $(PC32_TEST_BINS)
	@echo "====> Running PC 32-bit tests..."
	$(Q)for bin in $(PC32_TEST_BINS); do \
		echo "  [RUN] $$bin"; \
		timeout 5 stdbuf -oL -eL "$$bin" 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [PASS] $$bin (infinite loop = test complete)"; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] $$bin"; \
		else \
			echo "  [FAIL] $$bin (exit $$rc)"; \
		fi; \
	done

$(BIN_DIR)/linux32/%_pc32: tests/%.c $(TARGET_PC32)
	$(call print_cmd,CC[PC32_TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC32_CFLAGS) -o $@ $< $(PC32_LDFLAGS)

# ------------------------------------------------------ #
# Wrap Interceptor Test (PC, linked with --wrap)          #
# ------------------------------------------------------ #
WRAP_TEST_BIN := $(BIN_DIR)/linux/test_wrap_pc

test_wrap_pc: $(TARGET_PC) $(TARGET_WRAP_PC)
	@echo "====> Building + running wrap test..."
	$(Q)mkdir -p $(dir $(WRAP_TEST_BIN))
	$(Q)gcc $(PC_CFLAGS) -o $(WRAP_TEST_BIN) tests/test_wrap.c \
		-L$(LIB_DIR) -lramcast_wrap_pc -lramcast_pc -pthread $(WRAP_LDFLAGS)
	$(Q)$(WRAP_TEST_BIN)

# ------------------------------------------------------ #
# PC Debug Tests                                           #
# ------------------------------------------------------ #
DEBUG_PC_LDFLAGS := -Wl,--whole-archive -L$(LIB_DIR) -lramcast_debug_pc -Wl,--no-whole-archive -L$(LIB_DIR) -lramcast_pc -pthread

RAMCAST_CLIENT_BIN := $(BIN_DIR)/linux/test_ramcast_client

test_client: $(TARGET_DEBUG_PC) $(RAMCAST_CLIENT_BIN)
	@echo "====> RAMView test client built: $(RAMCAST_CLIENT_BIN)"

$(RAMCAST_CLIENT_BIN): tests/test_ramcast_client.c $(TARGET_PC) $(TARGET_DEBUG_PC)
	$(call print_cmd,CC[IPC_CLIENT],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< $(DEBUG_PC_LDFLAGS)

IPC_TEST_BIN := $(BIN_DIR)/linux/test_ipc_pc

test_ipc_pc: $(TARGET_DEBUG_PC) $(IPC_TEST_BIN)
	@echo "====> Running IPC integration test..."
	$(Q)$(IPC_TEST_BIN); \
		rc=$$?; \
		if [ $$rc -eq 0 ]; then echo "  [PASS] test_ipc_pc"; \
		else echo "  [FAIL] test_ipc_pc (exit $$rc)"; fi

$(IPC_TEST_BIN): tests/test_ipc.c $(TARGET_PC) $(TARGET_DEBUG_PC)
	$(call print_cmd,CC[IPC_TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< $(DEBUG_PC_LDFLAGS)

# ------------------------------------------------------ #
# RAMView host tools                                       #
# ------------------------------------------------------ #
RAMVIEW_CLI := $(BIN_DIR)/linux/ramview_cli

ramview_cli: $(RAMVIEW_CLI)
	@echo "====> RAMView CLI: $(RAMVIEW_CLI)"

$(RAMVIEW_CLI): tools/ramview/ramview_cli.c
	$(call print_cmd,CC[RAMVIEW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< -lrt

# RAMView GUI (Dear ImGui + SDL2). Host-only; requiere libsdl2-dev.
RAMVIEW_GUI := $(BIN_DIR)/linux/ramview_gui
IMGUI_DIR   := external/imgui

ramview_gui: $(RAMVIEW_GUI)
	@echo "====> RAMView GUI: $(RAMVIEW_GUI)"

$(RAMVIEW_GUI): tools/ramview/ramview_gui.cpp \
                tools/ramview/ramview_client.h
	@command -v pkg-config >/dev/null 2>&1 && pkg-config --exists sdl2 || \
		{ echo "ERROR: SDL2 dev no encontrado. Instala: sudo apt install libsdl2-dev"; exit 1; }
	$(call print_cmd,CXX[RAMVIEW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)g++ $(PC_CFLAGS) -O2 -std=c++17 \
		-I$(IMGUI_DIR) -I$(IMGUI_DIR)/backends \
		$(shell pkg-config --cflags sdl2) \
		-o $@ $< \
		$(IMGUI_DIR)/imgui.cpp \
		$(IMGUI_DIR)/imgui_draw.cpp \
		$(IMGUI_DIR)/imgui_tables.cpp \
		$(IMGUI_DIR)/imgui_widgets.cpp \
		$(IMGUI_DIR)/backends/imgui_impl_sdl2.cpp \
		$(IMGUI_DIR)/backends/imgui_impl_opengl3.cpp \
		$(shell pkg-config --libs sdl2) -lGL

test_debug_pc: $(TARGET_DEBUG_PC) $(TARGET_PC)
	@echo "====> Running PC debug tests..."
	$(Q)mkdir -p $(BIN_DIR)/linux
	$(Q)gcc $(PC_CFLAGS) -o $(BIN_DIR)/linux/test_debug_pc tests/test_debug.c $(DEBUG_PC_LDFLAGS)
	$(Q)echo "  [RUN] $(BIN_DIR)/linux/test_debug_pc"
	$(Q)timeout 5 stdbuf -oL -eL $(BIN_DIR)/linux/test_debug_pc 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [PASS] test_debug_pc (infinite loop = test complete)"; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] test_debug_pc"; \
		else \
			echo "  [FAIL] test_debug_pc (exit $$rc)"; \
		fi

DEBUG_PC32_LDFLAGS := -m32 -Wl,--whole-archive -L$(LIB_DIR) -lramcast_debug_pc32 -Wl,--no-whole-archive -L$(LIB_DIR) -lramcast_pc32 -pthread

test_debug_pc32: $(TARGET_DEBUG_PC32) $(TARGET_PC32)
	@echo "====> Running PC 32-bit debug tests..."
	$(Q)mkdir -p $(BIN_DIR)/linux32
	$(Q)gcc $(PC32_CFLAGS) -o $(BIN_DIR)/linux32/test_debug_pc32 tests/test_debug.c $(DEBUG_PC32_LDFLAGS)
	$(Q)echo "  [RUN] $(BIN_DIR)/linux32/test_debug_pc32"
	$(Q)timeout 5 stdbuf -oL -eL $(BIN_DIR)/linux32/test_debug_pc32 2>&1; \
		rc=$$?; \
		if [ $$rc -eq 124 ]; then \
			echo "  [PASS] test_debug_pc32 (infinite loop = test complete)"; \
		elif [ $$rc -eq 0 ]; then \
			echo "  [PASS] test_debug_pc32"; \
		else \
			echo "  [FAIL] test_debug_pc32 (exit $$rc)"; \
		fi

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

KOS_ADDONS_DIR ?= $(KOS_BASE)/addons

install_dreamcast: $(TARGET_HW) $(TARGET_WRAP_DC)
	@echo "====> Installing ramcast (Dreamcast) to $(KOS_ADDONS_DIR)..."
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/lib/dreamcast
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/include/ramcast
	$(Q)cp -r $(INC_DIR)/ramcast/. $(KOS_ADDONS_DIR)/include/ramcast/
	$(Q)cp $(TARGET_HW) $(KOS_ADDONS_DIR)/lib/dreamcast/
	$(Q)if [ -f $(TARGET_WRAP_DC) ]; then \
		cp $(TARGET_WRAP_DC) $(KOS_ADDONS_DIR)/lib/dreamcast/; \
		echo "  + wrap lib installed"; \
	fi
	$(Q)if [ -f $(TARGET_DEBUG_DC) ]; then \
		cp $(TARGET_DEBUG_DC) $(KOS_ADDONS_DIR)/lib/dreamcast/; \
		echo "  + debug lib installed"; \
	fi
	@echo "Installed! Library + full header tree (public + internal)."

uninstall_dreamcast:
	@echo "====> Uninstalling ramcast (Dreamcast) from $(KOS_ADDONS_DIR)..."
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast_dc.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast_wrap_dc.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast_debug_dc.a
	$(Q)rm -rf $(KOS_ADDONS_DIR)/include/ramcast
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

.PHONY: all pc pc32 wrap_pc wrap_pc32 test test-bin test_pc test_pc32 test_wrap_pc example demo_pc demo_pc32 install install_dreamcast install_linux install_linux32 install_all uninstall uninstall_dreamcast uninstall_linux uninstall_linux32 uninstall_all check config clean cleanall debug_pc debug_pc32 debug_dc test_debug_pc test_debug_pc32
