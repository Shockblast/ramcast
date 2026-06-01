# ------------------------------------------------------ #
# ramcast - Memory Manager Library                       #
# ------------------------------------------------------ #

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

# KOS toolchain — abort early if missing for non-PC targets
ifneq ($(filter pc test_pc clean cleanall,$(MAKECMDGOALS)),)
  SKIP_KOS := 1
endif
ifdef KOS_BASE
  include $(KOS_BASE)/Makefile.rules
endif

# Directories
BIN_DIR   := elf
LIB_DIR   := lib
BUILD_HW  := $(BUILD_DIR)/hw
BUILD_PC  := $(BUILD_DIR)/pc

# SH4ZAM dependency
SH4ZAM_DIR := ../deps/sh4zam

# Test sources — must match tests/*.c (KOS-dependent ones listed but skipped on PC)
TEST_SRCS := tests/test_ramcast.c \
             tests/test_alignment.c \
             tests/test_islands.c \
             tests/test_stress.c \
             tests/test_bench.c \
             tests/test_entities.c \
             tests/test_entity_bench.c \
             tests/test_sq_bench.c \
             tests/test_sq_stress.c \
             tests/test_erase.c \
             tests/test_assets.c \
             tests/test_external_pressure.c \
             tests/test_stack_config.c

# PC-compatible test sources (no arch/timer.h dependency)
PC_TEST_SRCS := tests/test_ramcast.c \
                tests/test_alignment.c \
                tests/test_islands.c \
                tests/test_stack_config.c \
                tests/test_erase.c \
                tests/test_entities.c \
                tests/test_assets.c

# Library source files
LIB_C_OBJS := src/core.o src/island.o src/managed.o src/stats.o src/audit.o src/entity.o src/asset.o
LIB_ASM_OBJS := src/core_sh4.o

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
  SH4ZAM_FLAG := -I$(SH4ZAM_DIR)/include -DWITH_SH4ZAM
endif

ALL_CFLAGS   := -I$(INC_DIR) $(KOS_CFLAGS) $(CUSTOM_CFLAGS)
HW_CFLAGS    := $(ALL_CFLAGS) $(HW_SQ_FLAG) $(SH4ZAM_FLAG) $(OPT_CFLAGS)
TEST_CFLAGS  := $(HW_CFLAGS)
ALL_LDFLAGS  := $(KOS_LDFLAGS)
ALL_LIBS     := $(CUSTOM_LIBS) $(KOS_LIBS)

# PC compilation
PC_CFLAGS   := -I$(INC_DIR) -DPLATFORM_PC $(OPT_CFLAGS) -Wall
PC_LDFLAGS  := -pthread -L$(LIB_DIR) -lramcast_pc

# SH4ZAM assembly object (HW only)
SH4ZAM_ASM_SRC := $(SH4ZAM_DIR)/source/sh4/shz_mem_sh4.s
ifeq ($(USE_SH4ZAM),no)
  SH4ZAM_ASM_OBJ :=
else
  SH4ZAM_ASM_OBJ := $(BUILD_HW)/shz_mem_sh4.o
endif

# Objects
OBJS_HW    := $(addprefix $(BUILD_HW)/,$(LIB_C_OBJS)) $(addprefix $(BUILD_HW)/,$(LIB_ASM_OBJS)) $(SH4ZAM_ASM_OBJ)
OBJS_PC    := $(addprefix $(BUILD_PC)/,$(LIB_C_OBJS))
TARGET_HW  := $(LIB_DIR)/libramcast.a
TARGET_PC  := $(LIB_DIR)/libramcast_pc.a

# ------------------------------------------------------ #
# Default                                                 #
# ------------------------------------------------------ #
all: $(TARGET_HW) test example

# ------------------------------------------------------ #
# HW (Dreamcast) — C rules                               #
# ------------------------------------------------------ #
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
# DC Tests & Demo                                         #
# ------------------------------------------------------ #
TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/%.elf,$(TEST_SRCS))
TARGET_EXAMPLE := $(BIN_DIR)/demo.elf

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

# ------------------------------------------------------ #
# PC Tests                                                #
# ------------------------------------------------------ #
PC_TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/%_pc,$(PC_TEST_SRCS))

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

$(BIN_DIR)/%_pc: tests/%.c $(TARGET_PC)
	$(call print_cmd,CC[PC_TEST],$<)
	$(Q)mkdir -p $(BIN_DIR)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< $(PC_LDFLAGS)

# ------------------------------------------------------ #
# PC Demo                                                 #
# ------------------------------------------------------ #
DEMO_PC := $(BIN_DIR)/demo_pc

demo_pc: $(TARGET_PC) $(DEMO_PC)
	@echo "====> Running PC demo..."
	$(Q)$(DEMO_PC)

$(DEMO_PC): examples/demo.c $(TARGET_PC)
	$(call print_cmd,CC[PC_DEMO],$<)
	$(Q)mkdir -p $(BIN_DIR)
	$(Q)gcc $(PC_CFLAGS) -o $@ $< $(PC_LDFLAGS)

# ------------------------------------------------------ #
# Install / Uninstall                                     #
# ------------------------------------------------------ #
KOS_ADDONS_DIR ?= $(KOS_BASE)/addons

install: $(TARGET_HW) $(TARGET_PC)
	@echo "====> Installing to $(KOS_ADDONS_DIR)..."
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/lib/dreamcast
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/lib/pc
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/include/ramcast
	$(Q)cp $(TARGET_HW) $(KOS_ADDONS_DIR)/lib/dreamcast/
	$(Q)[ -f $(TARGET_PC) ] && cp $(TARGET_PC) $(KOS_ADDONS_DIR)/lib/pc/ || true
	$(Q)cp $(INC_DIR)/ramcast.h $(KOS_ADDONS_DIR)/include/
	$(Q)cp $(INC_DIR)/ramcast/*.h $(KOS_ADDONS_DIR)/include/ramcast/
	@echo "Installed ramcast in $(KOS_ADDONS_DIR)!"

uninstall:
	@echo "====> Uninstalling ramcast..."
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast*.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/pc/libramcast*.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/include/ramcast.h
	$(Q)rm -rf $(KOS_ADDONS_DIR)/include/ramcast
	@echo "Uninstalled."

# ------------------------------------------------------ #
# Utility                                                 #
# ------------------------------------------------------ #
config:
	@echo "=== ramcast Configuration ==="
	@echo "USE_SQ:     $(if $(filter no,$(USE_SQ)),no,yes)"
	@echo "DEBUG:      $(DEBUG)"
	@echo "GUARDS:     $(WITH_GUARDS)"
	@echo "LOGGING:    $(WITH_MEM_LOGGING)"
	@echo "BUILD_DIR:  $(BUILD_DIR)"
	@echo "KOS_BASE:   $(KOS_BASE)"

clean:
	@echo "====> Cleaning..."
	$(Q)rm -rf $(BUILD_DIR) $(BIN_DIR) $(LIB_DIR)
	$(Q)rm -f *.elf *.bin *.a

cleanall: clean
	$(Q)find . -name "*.d" -delete
	@echo "Deep clean done."

-include $(BUILD_DIR)/*.d
-include $(BUILD_DIR)/**/*.d

.PHONY: all pc test test_pc example demo_pc install uninstall config clean cleanall
