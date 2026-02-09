# ------------------------------------------------------ #
# ramcast - Object Definitions                      #
# ------------------------------------------------------ #

# Library source files
LIB_OBJS := \
	src/core.o \
	src/island.o \
	src/managed.o \
	src/stats.o \
	src/audit.o \
	src/entity.o \
	src/asset.o

# Test source files
TEST_SRCS := \
	tests/test_ramcast.c \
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

# Example source files
EXAMPLE_OBJS := \
	examples/demo.o
