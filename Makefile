# ------------------------------------------------------ #
# ramcast - Memory Manager Library                  #
# Standalone library for Dreamcast memory management     #
# ------------------------------------------------------ #


# Include user configuration
include config.mk

# Verbosity control
ifeq ($(VERBOSE),1)
  Q :=
else
  Q := @
endif

# Pretty print helper
define print_cmd
  @echo "  $(1)	$(2)"
endef

# Include object definitions
include objs.mk

# KOS Rules (provides KOS_CC, KOS_CFLAGS, KOS_LDFLAGS, KOS_LIBS, etc.)
ifdef KOS_BASE
include $(KOS_BASE)/Makefile.rules
endif

# --- Directories ---
BIN_DIR   := elf
LIB_DIR   := lib

# --- Libraries ---
TARGET_LIB     = $(LIB_DIR)/libramcast.a
TARGET_LIB_EMU = $(LIB_DIR)/libramcast_emu.a
TARGET_LIB_STD = $(LIB_DIR)/libramcast_std.a
TARGET_EXAMPLE = $(BIN_DIR)/demo.elf

# --- Object Directories ---
BUILD_HW  := $(BUILD_DIR)/hw
BUILD_EMU := $(BUILD_DIR)/emu
BUILD_STD := $(BUILD_DIR)/std

# Define objects for all versions (C + ASM)
OBJS_HW  := $(addprefix $(BUILD_HW)/,$(LIB_OBJS)) $(addprefix $(BUILD_HW)/,$(LIB_ASM_OBJS))
OBJS_EMU := $(addprefix $(BUILD_EMU)/,$(LIB_OBJS)) $(addprefix $(BUILD_EMU)/,$(LIB_ASM_OBJS))
OBJS_STD := $(addprefix $(BUILD_STD)/,$(LIB_OBJS)) $(addprefix $(BUILD_STD)/,$(LIB_ASM_OBJS))

# Combine KOS flags with our custom flags
ALL_CFLAGS = -I$(INC_DIR) $(KOS_CFLAGS) $(CUSTOM_CFLAGS)
ALL_LDFLAGS = $(KOS_LDFLAGS)
ALL_LIBS = $(CUSTOM_LIBS) $(KOS_LIBS)

# Flags for Hardware Version
HW_CFLAGS  = $(ALL_CFLAGS) -DRAMCAST_USE_SQ
# Flags for Emulator Version
EMU_CFLAGS = $(ALL_CFLAGS) -DRAMCAST_USE_SQ
# Flags for Standard Version
STD_CFLAGS = $(ALL_CFLAGS) -URAMCAST_USE_SQ

# ------------------------------------------------------ #
# Build Rules                                            #
# ------------------------------------------------------ #

# Default target
all: $(TARGET_LIB) $(TARGET_LIB_EMU) $(TARGET_LIB_STD) test example

# Hardware Library
$(TARGET_LIB): $(OBJS_HW)
	$(call print_cmd,AR[HW],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_AR) rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)$(KOS_STRIP) -g $@

# Emulator Library
$(TARGET_LIB_EMU): $(OBJS_EMU)
	$(call print_cmd,AR[EMU],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_AR) rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)$(KOS_STRIP) -g $@

# Standard Library
$(TARGET_LIB_STD): $(OBJS_STD)
	$(call print_cmd,AR[STD],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_AR) rcs $@ $^
	$(call print_cmd,STRIP,$@)
	$(Q)$(KOS_STRIP) -g $@

# Build tests
# (Default to the library specified in config.mk via TARGET_SEL)
ifeq ($(RAMCAST_TARGET),hardware)
    TARGET_LINK_LIB = $(TARGET_LIB)
    TEST_CFLAGS     = -DRAMCAST_USE_SQ
else ifeq ($(RAMCAST_TARGET),emulator)
    TARGET_LINK_LIB = $(TARGET_LIB_EMU)
    TEST_CFLAGS     = -DRAMCAST_USE_SQ
else
    TARGET_LINK_LIB = $(TARGET_LIB_STD)
    TEST_CFLAGS     =
endif

TEST_BINS = $(patsubst tests/%.c,$(BIN_DIR)/%.elf,$(TEST_SRCS))

test: $(TARGET_LIB) $(TARGET_LIB_EMU) $(TARGET_LIB_STD) $(TEST_BINS)

$(BIN_DIR)/%.elf: $(BUILD_DIR)/tests/%.o $(TARGET_LINK_LIB)
	$(call print_cmd,LD[TEST],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_LINK_LIB) $(ALL_LIBS)

# Build example
example: $(TARGET_EXAMPLE)

$(TARGET_EXAMPLE): $(TARGET_LINK_LIB) $(addprefix $(BUILD_DIR)/,$(EXAMPLE_OBJS))
	$(call print_cmd,LD[EX],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) $(ALL_LDFLAGS) -o $@ $(addprefix $(BUILD_DIR)/,$(EXAMPLE_OBJS)) $(TARGET_LINK_LIB) $(ALL_LIBS)

# Compile rules for HW version
$(BUILD_HW)/%.o: %.c
	$(call print_cmd,CC[HW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(HW_CFLAGS) -MMD -MP -o $@ $<

# Compile rules for EMU version
$(BUILD_EMU)/%.o: %.c
	$(call print_cmd,CC[EMU],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(EMU_CFLAGS) -MMD -MP -o $@ $<

# Compile rules for STD version
$(BUILD_STD)/%.o: %.c
	$(call print_cmd,CC[STD],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(STD_CFLAGS) -MMD -MP -o $@ $<

# ASM compile rules for HW version
$(BUILD_HW)/%.o: %.S
	$(call print_cmd,AS[HW],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(HW_CFLAGS) -x assembler-with-cpp -MMD -MP -o $@ $<

# ASM compile rules for EMU version
$(BUILD_EMU)/%.o: %.S
	$(call print_cmd,AS[EMU],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(EMU_CFLAGS) -x assembler-with-cpp -MMD -MP -o $@ $<

# ASM compile rules for STD version
$(BUILD_STD)/%.o: %.S
	$(call print_cmd,AS[STD],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(STD_CFLAGS) -x assembler-with-cpp -MMD -MP -o $@ $<

# General rules for tests and examples
$(BUILD_DIR)/%.o: %.c
	$(call print_cmd,CC,$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(KOS_CC) -c $(ALL_CFLAGS) $(TEST_CFLAGS) -MMD -MP -o $@ $<

# Include dependency files
-include $(BUILD_DIR)/*.d
-include $(BUILD_DIR)/**/*.d
-include $(BUILD_DIR)/**/**/*.d

# ------------------------------------------------------ #
# Utility Targets                                        #
# ------------------------------------------------------ #

# Show configuration
config:
	@echo "============================"
	@echo "ramcast Configuration"
	@echo "============================"
	@echo "TARGET: $(RAMCAST_TARGET)"
	@echo "LIBS:   HW, EMU, STD"
	@echo "============================"

# ------------------------------------------------------ #
# Installation (KOS Addons)                              #
# ------------------------------------------------------ #

KOS_ADDONS_DIR ?= $(KOS_BASE)/addons

install: $(TARGET_LIB) $(TARGET_LIB_EMU) $(TARGET_LIB_STD) pc
	@echo "====> Installing to $(KOS_ADDONS_DIR)..."
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/lib/dreamcast
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/lib/pc
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/include
	$(Q)mkdir -p $(KOS_ADDONS_DIR)/include/ramcast
	$(Q)cp $(TARGET_LIB) $(KOS_ADDONS_DIR)/lib/dreamcast/
	$(Q)cp $(TARGET_LIB_EMU) $(KOS_ADDONS_DIR)/lib/dreamcast/
	$(Q)cp $(TARGET_LIB_STD) $(KOS_ADDONS_DIR)/lib/dreamcast/
	$(Q)cp $(INC_DIR)/ramcast.h $(KOS_ADDONS_DIR)/include/
	$(Q)cp $(INC_DIR)/ramcast/*.h $(KOS_ADDONS_DIR)/include/ramcast/
	@# Install PC variant if it exists
	$(Q)[ -f $(PC_LIB) ] && cp $(PC_LIB) $(KOS_ADDONS_DIR)/lib/pc/ || true
	@echo "✅ Installed ramcast variants (DC and PC) in $(KOS_ADDONS_DIR)!"

uninstall:
	@echo "====> Uninstalling ramcast..."
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast*.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/lib/pc/libramcast*.a
	$(Q)rm -f $(KOS_ADDONS_DIR)/include/ramcast.h
	$(Q)rm -rf $(KOS_ADDONS_DIR)/include/ramcast
	@echo "🗑️  Uninstalled."

# Clean
clean:
	@echo "====> Cleaning build artifacts..."
	$(Q)rm -rf $(BUILD_DIR)
	$(Q)rm -rf $(BIN_DIR)
	$(Q)rm -rf $(LIB_DIR)
	$(Q)rm -f *.elf *.bin *.a

# Clean everything including dependencies
cleanall: clean
	${Q}echo "====> Cleaning all generated files..."
	${Q}find . -name "*.d" -delete
	${Q}echo "Deep clean complete!"

# PC Build Rules (Linux/host)
# ------------------------------------------------------ #

PC_BUILD_DIR := $(BUILD_DIR)/pc
PC_LIB       := $(LIB_DIR)/libramcast_pc.a
PC_BASE_CFLAGS := -I$(INC_DIR) -DPLATFORM_PC -DRAMCAST_EMULATOR_MODE -g -O2 -fPIC -Wall

pc: $(PC_LIB)

# PC Generic Library
$(PC_LIB): $(addprefix $(PC_BUILD_DIR)/,$(LIB_OBJS))
	$(call print_cmd,AR[PC],$@)
	$(Q)mkdir -p $(dir $@)
	$(Q)ar rcs $@ $^

$(PC_BUILD_DIR)/%.o: %.c
	$(call print_cmd,CC[PC],$<)
	$(Q)mkdir -p $(dir $@)
	$(Q)gcc -c $(PC_BASE_CFLAGS) -MMD -MP -o $@ $<

# PC Test Build
# ------------------------------------------------------ #
# Tests that depend on KOS (arch/timer.h) are excluded
PC_TEST_SRCS := \
	tests/test_ramcast.c \
	tests/test_alignment.c \
	tests/test_islands.c \
	tests/test_stack_config.c \
	tests/test_erase.c \
	tests/test_entities.c \
	tests/test_assets.c

PC_TEST_BINS := $(patsubst tests/%.c,$(BIN_DIR)/%_pc,$(PC_TEST_SRCS))
PC_TEST_CFLAGS := -I$(INC_DIR) -DPLATFORM_PC -DRAMCAST_EMULATOR_MODE -g -O2 -Wall
PC_TEST_LDFLAGS := -pthread -L$(LIB_DIR) -lramcast_pc

test_pc: $(PC_LIB) $(PC_TEST_BINS)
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

$(BIN_DIR)/%_pc: tests/%.c $(PC_LIB)
	$(call print_cmd,CC[PC_TEST],$<)
	$(Q)mkdir -p $(BIN_DIR)
	$(Q)gcc $(PC_TEST_CFLAGS) -o $@ $< $(PC_TEST_LDFLAGS)

.PHONY: all test example config clean cleanall install uninstall pc test_pc
