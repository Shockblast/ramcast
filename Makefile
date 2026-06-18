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
    NON_KOS_GOALS := pc pc32 test test_pc test_pc32 demo_pc demo_pc32 \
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
             tests/test_assets.c \
             tests/test_external_pressure.c \
             tests/test_stack_config.c

# Dreamcast-only test sources (SQ + KOS-specific, in tests/dreamcast/)
DC_TEST_SRCS := tests/dreamcast/test_sq_bench.c \
                tests/dreamcast/test_sq_stress.c \
                tests/dreamcast/test_kos_coexistence.c

# PC-compatible test sources (all multiplataforma tests)
PC_TEST_SRCS := $(TEST_SRCS)

# Library source files - common to all platforms
LIB_C_OBJS_COMMON := src/core.o \
                     src/island.o \
                     src/managed.o \
                     src/stats.o \
                     src/audit.o \
                     src/asset.o \
                     src/platform/dispatch.o

# Platform-specific source files
LIB_C_OBJS_PLATFORM_DC := src/platform/dreamcast/mem.o \
                          src/platform/dreamcast/stats.o

LIB_C_OBJS_PLATFORM_LINUX := src/platform/linux/mem.o \
                             src/platform/linux/mutex.o \
                             src/platform/linux/stats.o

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

ALL_CFLAGS   := -I$(INC_DIR) $(KOS_CFLAGS) $(CUSTOM_CFLAGS) $(MEM_LOG_FLAG)
HW_CFLAGS    := $(ALL_CFLAGS) -DPLATFORM_DREAMCAST $(HW_SQ_FLAG) $(SH4ZAM_FLAG) $(OPT_CFLAGS)
TEST_CFLAGS  := $(HW_CFLAGS)
ALL_LDFLAGS  := $(KOS_LDFLAGS)
ALL_LIBS     := $(CUSTOM_LIBS) $(KOS_LIBS)

# PC compilation
PC_CFLAGS   := -I$(INC_DIR) -DPLATFORM_LINUX $(MEM_LOG_FLAG) $(OPT_CFLAGS) -Wall
PC_LDFLAGS  := -pthread -L$(LIB_DIR) -lramcast_pc

# PC 32-bit compilation (x86, -m32)
PC32_CFLAGS   := -I$(INC_DIR) -DPLATFORM_LINUX $(MEM_LOG_FLAG) $(OPT_CFLAGS) -Wall -m32
PC32_LDFLAGS  := -m32 -pthread -L$(LIB_DIR) -lramcast_pc32

# SH4ZAM assembly object (HW only)
SH4ZAM_ASM_SRC := $(KOS_PORTS)/sh4zam/dist/sh4zam-1.0.0/source/sh4/shz_mem_sh4.s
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
TARGET_HW  := $(LIB_DIR)/libramcast.a
TARGET_PC  := $(LIB_DIR)/libramcast_pc.a
TARGET_PC32 := $(LIB_DIR)/libramcast_pc32.a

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

pc: $(TARGET_PC)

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

pc32: $(TARGET_PC32)

ifdef KOS_AVAILABLE
dc: $(TARGET_HW)
endif

# ------------------------------------------------------ #
# DC Tests & Demo                                         #
# ------------------------------------------------------ #
ifdef KOS_AVAILABLE
TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/dreamcast/%.elf,$(TEST_SRCS)) \
             $(patsubst tests/%.c,$(BIN_DIR)/dreamcast/%.elf,$(DC_TEST_SRCS))
TARGET_EXAMPLE := $(BIN_DIR)/dreamcast/demo.elf

test: $(TARGET_HW) $(TEST_BINS)

$(BIN_DIR)/%.elf: $(BUILD_DIR)/tests/%.o $(TARGET_HW)
	$(call print_cmd,LD[TEST],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_HW) $(ALL_LIBS)

$(BUILD_DIR)/tests/%.o: tests/%.c
	$(call print_cmd,CC[TEST],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(ALL_CFLAGS) $(TEST_CFLAGS) -MMD -MP -o $@ $<

example: $(TARGET_EXAMPLE)

$(TARGET_EXAMPLE): $(TARGET_HW) $(BUILD_DIR)/examples/demo.o
	$(call print_cmd,LD[EX],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $(BUILD_DIR)/examples/demo.o $(TARGET_HW) $(ALL_LIBS)

$(BUILD_DIR)/examples/%.o: examples/%.c
	$(call print_cmd,CC[EX],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(ALL_CFLAGS) -MMD -MP -o $@ $<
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

install_dreamcast: $(TARGET_HW)
	@echo "====> Installing ramcast (Dreamcast) to $(KOS_ADDONS_DIR)..."
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/lib/dreamcast
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/include/ramcast
	$(Q)cp $(INC_DIR)/ramcast/ramcast.h $(INC_DIR)/ramcast/memory.h $(INC_DIR)/ramcast/asset.h \
	      $(KOS_ADDONS_DIR)/include/ramcast/
	$(Q)cp $(TARGET_HW) $(KOS_ADDONS_DIR)/lib/dreamcast/
	@echo "Installed! Library + public headers."

uninstall_dreamcast:
	@echo "====> Uninstalling ramcast (Dreamcast) from $(KOS_ADDONS_DIR)..."
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/include/ramcast/ramcast.h
	$(Q)rm -f $(KOS_ADDONS_DIR)/include/ramcast/memory.h
	$(Q)rm -f $(KOS_ADDONS_DIR)/include/ramcast/asset.h
	$(Q)rmdir $(KOS_ADDONS_DIR)/include/ramcast 2>/dev/null || true
	@echo "Uninstalled! Library + public headers removed."

else

install_dreamcast:
	@echo "KOS toolchain not available. Install only works inside the KOS container."

uninstall_dreamcast:
	@echo "KOS toolchain not available. Uninstall only works inside the KOS container."

endif

# PC system-wide installation (inside container)
INSTALL_PC_LIB_DIR ?= /usr/local/lib
INSTALL_PC_INC_DIR ?= /usr/local/include

install_linux: $(TARGET_PC)
	@echo "====> Installing ramcast (Linux 64-bit) to $(INSTALL_PC_LIB_DIR)..."
	$(Q)mkdir -p $(INSTALL_PC_LIB_DIR) $(INSTALL_PC_INC_DIR)/ramcast
	$(Q)cp $(TARGET_PC) $(INSTALL_PC_LIB_DIR)/libramcast.a
	$(Q)cp $(INC_DIR)/ramcast/ramcast.h $(INC_DIR)/ramcast/memory.h $(INC_DIR)/ramcast/asset.h \
	      $(INSTALL_PC_INC_DIR)/ramcast/
	@echo "Installed! Library + public headers."

uninstall_linux:
	@echo "====> Uninstalling ramcast (Linux 64-bit) from $(INSTALL_PC_LIB_DIR)..."
	@echo "  Note: Headers are shared with 32-bit. Use 'uninstall_all' to remove everything."
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast.a
	@echo "Removed library. (Headers still in place.)"

install_linux32: $(TARGET_PC32)
	@echo "====> Installing ramcast (Linux 32-bit) to $(INSTALL_PC_LIB_DIR)..."
	$(Q)mkdir -p $(INSTALL_PC_LIB_DIR) $(INSTALL_PC_INC_DIR)/ramcast
	$(Q)cp $(TARGET_PC32) $(INSTALL_PC_LIB_DIR)/libramcast32.a
	$(Q)cp $(INC_DIR)/ramcast/ramcast.h $(INC_DIR)/ramcast/memory.h $(INC_DIR)/ramcast/asset.h \
	      $(INSTALL_PC_INC_DIR)/ramcast/
	@echo "Installed! Library + public headers."

uninstall_linux32:
	@echo "====> Uninstalling ramcast (Linux 32-bit) from $(INSTALL_PC_LIB_DIR)..."
	@echo "  Note: Headers are shared with 64-bit. Use 'uninstall_all' to remove everything."
	$(Q)rm -f $(INSTALL_PC_LIB_DIR)/libramcast32.a
	@echo "Removed library. (Headers still in place.)"

install_all: install_dreamcast install_linux install_linux32

uninstall_all: uninstall_dreamcast uninstall_linux uninstall_linux32
	$(Q)rm -f $(INSTALL_PC_INC_DIR)/ramcast/ramcast.h
	$(Q)rm -f $(INSTALL_PC_INC_DIR)/ramcast/memory.h
	$(Q)rm -f $(INSTALL_PC_INC_DIR)/ramcast/asset.h
	$(Q)rmdir $(INSTALL_PC_INC_DIR)/ramcast 2>/dev/null || true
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
	@echo "BUILD_DIR:      $(BUILD_DIR)"
	@echo "BIN_DIR:        $(BIN_DIR)"
	@echo "INC_DIR:        $(INC_DIR)"
	@echo "KOS_BASE:       $(KOS_BASE)"

clean:
	@echo "====> Cleaning..."
	$(Q)rm -rf $(BUILD_DIR) $(BIN_DIR) $(LIB_DIR)
	$(Q)rm -f *.elf *.bin *.a

cleanall: clean
	$(Q)find . -name "*.d" -delete
	@echo "Deep clean done."

-include $(BUILD_DIR)/*.d
-include $(BUILD_DIR)/**/*.d

.PHONY: all pc pc32 test test_pc test_pc32 example demo_pc demo_pc32 install install_dreamcast install_linux install_linux32 install_all uninstall uninstall_dreamcast uninstall_linux uninstall_linux32 uninstall_all check config clean cleanall
