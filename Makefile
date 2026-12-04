# Plain Makefile alternative to CMakeLists.txt, for environments without
# CMake. Builds the static library, the unit test binaries, and the PTY
# demo example. Mirrors the same compiler flags as the CMake build.
#
# Usage:
#   make            # build library + tests + example
#   make test       # build and run all unit tests
#   make clean

CC      ?= cc
AR      ?= ar
CFLAGS  ?= -std=c99 -Wall -Wextra -Wpedantic -Wshadow -Werror -O2 -g
INCLUDES = -Iinclude -Ithird_party/unity -Itest

BUILD_DIR = build-make

LIB_SRCS = src/modbus_crc.c src/modbus_regmap.c src/modbus_slave.c
LIB_OBJS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))
LIB      = $(BUILD_DIR)/libmodbus_rtu_slave.a

UNITY_SRC = third_party/unity/unity.c
UNITY_OBJ = $(BUILD_DIR)/unity.o

MOCK_SRC = test/mock_transport.c
MOCK_OBJ = $(BUILD_DIR)/mock_transport.o

TEST_NAMES = test_crc test_framing test_function_codes test_regmap
TEST_BINS  = $(patsubst %,$(BUILD_DIR)/%,$(TEST_NAMES))

.PHONY: all test clean examples

all: $(LIB) $(TEST_BINS) examples

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

$(LIB): $(LIB_OBJS) | $(BUILD_DIR)
	$(AR) rcs $@ $(LIB_OBJS)

$(UNITY_OBJ): $(UNITY_SRC) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

$(MOCK_OBJ): $(MOCK_SRC) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD_DIR)/%: test/%.c $(LIB) $(UNITY_OBJ) $(MOCK_OBJ) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(INCLUDES) $< $(UNITY_OBJ) $(MOCK_OBJ) $(LIB) -o $@

test: $(TEST_BINS)
	@set -e; for t in $(TEST_BINS); do echo "== $$t =="; ./$$t; done

examples: $(LIB) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(INCLUDES) -Iexamples/pty_demo \
		examples/pty_demo/demo_device.c examples/pty_demo/pty_transport.c \
		$(LIB) -lm -o $(BUILD_DIR)/modbus_pty_demo

clean:
	rm -rf $(BUILD_DIR)
