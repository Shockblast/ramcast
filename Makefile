# ------------------------------------------------------ #
# ramcast - Memory Manager Library                  #
# Standalone library for Dreamcast memory management     #
# ------------------------------------------------------ #


# Include user configuration
include config.mk

# Include object definitions
include objs.mk

# KOS Rules (provides KOS_CC, KOS_CFLAGS, KOS_LDFLAGS, KOS_LIBS, etc.)
include $(KOS_BASE)/Makefile.rules

# --- Directories ---
BIN_DIR   := elf

TARGET_LIB = libramcast.a
TARGET_EXAMPLE = $(BIN_DIR)/demo.elf

# When make is invoked by "make VERBOSE=1" print commands
ifdef VERBOSE
Q :=
else
Q := @
endif

# ------------------------------------------------------ #
# Build Flags                                            #
# ------------------------------------------------------ #

# Combine KOS flags with our custom flags
ALL_CFLAGS = $(KOS_CFLAGS) $(CUSTOM_CFLAGS) -I$(INC_DIR)
ALL_LDFLAGS = $(KOS_LDFLAGS)
ALL_LIBS = $(CUSTOM_LIBS) $(KOS_LIBS)

# ------------------------------------------------------ #
# Build Rules                                            #
# ------------------------------------------------------ #

# Default target
all: $(TARGET_LIB) test example

# Build library
$(TARGET_LIB): $(addprefix $(BUILD_DIR)/,$(LIB_OBJS))
	${Q}echo "====> Creating library: $@"
	${Q}mkdir -p $(dir $@)
	${Q}$(KOS_AR) rcs $@ $^
	${Q}echo "Library created successfully!"

# Build tests
TEST_BINS = $(patsubst tests/%.c,$(BIN_DIR)/%.elf,$(TEST_SRCS))

test: $(TARGET_LIB) $(TEST_BINS)

$(BIN_DIR)/%.elf: $(BUILD_DIR)/tests/%.o $(TARGET_LIB)
	${Q}echo "====> Linking test: $@"
	${Q}mkdir -p $(dir $@)
	${Q}$(KOS_CC) $(ALL_LDFLAGS) -o $@ $< $(TARGET_LIB) $(ALL_LIBS)
	${Q}echo "Test $@ created!"

# Build example
example: $(TARGET_EXAMPLE)

$(TARGET_EXAMPLE): $(TARGET_LIB) $(addprefix $(BUILD_DIR)/,$(EXAMPLE_OBJS))
	${Q}echo "====> Linking example: $@"
	${Q}mkdir -p $(dir $@)
	${Q}$(KOS_CC) $(ALL_LDFLAGS) -o $@ $(addprefix $(BUILD_DIR)/,$(EXAMPLE_OBJS)) $(TARGET_LIB) $(ALL_LIBS)
	${Q}echo "Example executable created!"

# Compile source files
$(BUILD_DIR)/%.o: %.c
	${Q}echo "====> Compiling: $<"
	${Q}mkdir -p $(dir $@)
	${Q}$(KOS_CC) -c $(ALL_CFLAGS) -MMD -MP -o $@ $<

# Include dependency files
-include $(BUILD_DIR)/*.d
-include $(BUILD_DIR)/**/*.d

# ------------------------------------------------------ #
# Utility Targets                                        #
# ------------------------------------------------------ #

# Show configuration
config:
	@echo "============================"
	@echo "ramcast Configuration"
	@echo "============================"
	@echo "KOS_BASE:      $(KOS_BASE)"
	@echo "KOS_PORTS:     $(KOS_PORTS)"
	@echo "WITH_32MB_RAM: $(WITH_32MB_RAM)"
	@echo "DEBUG:         $(DEBUG)"
	@echo "WITH_GUARDS:   $(WITH_GUARDS)"
	@echo "============================"

# ------------------------------------------------------ #
# Installation (KOS Addons)                              #
# ------------------------------------------------------ #

KOS_ADDONS_DIR ?= $(KOS_BASE)/addons

install: $(TARGET_LIB)
	${Q}echo "====> Installing to $(KOS_ADDONS_DIR)..."
	${Q}mkdir -p $(KOS_ADDONS_DIR)/lib/dreamcast
	${Q}mkdir -p $(KOS_ADDONS_DIR)/include/ramcast
	${Q}cp $(TARGET_LIB) $(KOS_ADDONS_DIR)/lib/dreamcast/
	${Q}cp $(INC_DIR)/ramcast.h $(KOS_ADDONS_DIR)/include/ramcast/
	${Q}cp -r $(INC_DIR)/ramcast/* $(KOS_ADDONS_DIR)/include/ramcast/
	${Q}echo "✅ Installed libramcast.a and headers in include/ramcast/!"

uninstall:
	${Q}echo "====> Uninstalling ramcast..."
	${Q}rm -f $(KOS_ADDONS_DIR)/lib/dreamcast/libramcast.a
	${Q}rm -f $(KOS_ADDONS_DIR)/include/ramcast.h
	${Q}rm -rf $(KOS_ADDONS_DIR)/include/ramcast
	${Q}echo "🗑️  Uninstalled."

# Clean
clean:
	${Q}echo "====> Cleaning build artifacts..."
	${Q}rm -rf $(BUILD_DIR)
	${Q}rm -rf $(BIN_DIR)
	${Q}rm -f $(TARGET_LIB)
	${Q}rm -f *.elf *.bin *.a
	${Q}echo "Clean complete!"

# Clean everything including dependencies
cleanall: clean
	${Q}echo "====> Cleaning all generated files..."
	${Q}find . -name "*.d" -delete
	${Q}echo "Deep clean complete!"

# ------------------------------------------------------ #
# Phony Targets                                          #
# ------------------------------------------------------ #

.PHONY: all test example config clean cleanall install uninstall
