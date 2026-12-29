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

TEST_NAMES = test_crc test_framing test_function_codes test_regmap fuzz_slave
TEST_BINS  = $(patsubst %,$(BUILD_DIR)/%,$(TEST_NAMES))

.PHONY: all test clean examples sanitize fuzz arm lint coverage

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

# The whole test suite with address and undefined-behaviour checks.
sanitize:
	$(MAKE) test BUILD_DIR=$(BUILD_DIR)/sanitize \
		CFLAGS="$(CFLAGS) -O1 -fsanitize=address,undefined -fno-sanitize-recover=all"

# Coverage-guided fuzzing; needs clang. FUZZ_SECONDS sets the duration.
FUZZ_SECONDS ?= 60
fuzz: | $(BUILD_DIR)
	clang -std=c99 -g -O1 $(INCLUDES) -DFUZZ_LIBFUZZER -fsanitize=fuzzer,address,undefined \
		-fno-sanitize-recover=all test/fuzz_slave.c $(MOCK_SRC) $(LIB_SRCS) -o $(BUILD_DIR)/fuzz
	mkdir -p $(BUILD_DIR)/corpus
	$(BUILD_DIR)/fuzz -max_total_time=$(FUZZ_SECONDS) -max_len=2000 $(BUILD_DIR)/corpus

# Line and branch coverage of src/ by the tests; fails below COVERAGE_MIN percent of lines.
COVERAGE_MIN ?= 95
coverage:
	$(MAKE) test BUILD_DIR=$(BUILD_DIR)/coverage CFLAGS="$(CFLAGS) -O0 --coverage"
	@cd $(BUILD_DIR)/coverage && gcov -b $(patsubst src/%.c,%.o,$(LIB_SRCS)) | \
		awk -F'[:% ]+' '/^File .*src\// {f=$$2; ok=1; print} /^File/ && !/src\// {ok=0} \
			ok && /^(Lines|Branches|Taken)/ {print "  " $$0} \
			ok && /^Lines/ {if ($$3+0 < $(COVERAGE_MIN)) bad=1} \
			END {if (bad) {print "Line coverage is below $(COVERAGE_MIN) percent"; exit 1}}'

# Build for the smallest and a common Cortex-M; needs arm-none-eabi-gcc.
arm:
	@set -e; for cpu in cortex-m0 cortex-m4; do \
		mkdir -p $(BUILD_DIR)/$$cpu; \
		for src in $(LIB_SRCS); do \
			arm-none-eabi-gcc -std=c99 -mcpu=$$cpu -mthumb -Os -ffreestanding -Wall -Wextra \
				-Wpedantic -Wshadow -Werror -Iinclude -c $$src \
				-o $(BUILD_DIR)/$$cpu/$$(basename $$src .c).o; \
		done; \
		echo "== $$cpu =="; arm-none-eabi-size -t $(BUILD_DIR)/$$cpu/*.o; \
	done

lint:
	cppcheck --enable=warning,performance,portability --error-exitcode=1 --inline-suppr -q -Iinclude src

clean:
	rm -rf $(BUILD_DIR)
