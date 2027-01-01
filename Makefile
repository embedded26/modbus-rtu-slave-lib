# Plain Makefile alternative to CMakeLists.txt, for environments without
# CMake. Builds the static library, the unit test binaries, and the
# demo programs. Mirrors the same compiler flags as the CMake build.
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

LIB_SRCS = src/modbus_crc.c src/modbus_regmap.c src/modbus_slave.c src/modbus_pdu.c src/modbus_tcp.c
LIB_OBJS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))
LIB      = $(BUILD_DIR)/libmodbus_rtu_slave.a

UNITY_SRC = third_party/unity/unity.c
UNITY_OBJ = $(BUILD_DIR)/unity.o

MOCK_SRC = test/mock_transport.c
MOCK_OBJ = $(BUILD_DIR)/mock_transport.o

TEST_NAMES = test_crc test_framing test_function_codes test_regmap test_tcp fuzz_slave
TEST_BINS  = $(patsubst %,$(BUILD_DIR)/%,$(TEST_NAMES))

.PHONY: all test clean examples sanitize fuzz arm lint coverage board test-board test-lwip tcp-board test-tcp-board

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
	$(CC) $(CFLAGS) $(INCLUDES) -Iexamples/demo_map -Iexamples/pty_demo \
		examples/pty_demo/demo_device.c examples/pty_demo/pty_transport.c examples/demo_map/demo_map.c \
		$(LIB) -lm -o $(BUILD_DIR)/modbus_pty_demo
	$(CC) $(CFLAGS) $(INCLUDES) -Iexamples/demo_map \
		examples/tcp_demo/demo_server.c examples/demo_map/demo_map.c \
		$(LIB) -lm -o $(BUILD_DIR)/modbus_tcp_demo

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

# The STM32F446 example, and its tests on an emulated Nucleo-F446RE.
BOARD_SRCS = $(wildcard examples/stm32f446/*.c)
BOARD_ELF  = $(BUILD_DIR)/modbus_f446re.elf
RENODE    ?= .renode

$(BOARD_ELF): $(BOARD_SRCS) $(LIB_SRCS) $(wildcard include/*.h) examples/stm32f446/stm32f446re.ld | $(BUILD_DIR)
	arm-none-eabi-gcc -std=c99 -mcpu=cortex-m4 -mthumb -Os -g -Wall -Wextra -Wpedantic -Wshadow -Werror \
		-Iinclude -ffunction-sections -fdata-sections -nostartfiles --specs=nano.specs \
		-T examples/stm32f446/stm32f446re.ld -Wl,--gc-sections $(BOARD_SRCS) $(LIB_SRCS) -o $@
	arm-none-eabi-size $@

board: $(BOARD_ELF)

$(RENODE)/version: tools/install-renode.sh examples/tools/requirements.txt
	tools/install-renode.sh $(RENODE)
	$(RENODE)/python/bin/pip install --quiet --disable-pip-version-check -r examples/tools/requirements.txt
	touch $@

test-board: $(BOARD_ELF) $(RENODE)/version
	mkdir -p $(BUILD_DIR)/board
	cd $(BUILD_DIR)/board && PATH="$(abspath $(RENODE))/python/bin:$$PATH" \
		$(abspath $(RENODE))/app/renode-test $(CURDIR)/test/board/modbus_f446re.robot
	PATH="$(abspath $(RENODE))/python/bin:$$PATH" test/board/run_pymodbus.sh $(RENODE)/app/renode $(BOARD_ELF)

# Modbus TCP with lwIP. The sources of lwIP are fetched, they are not part of this repository.
LWIP      ?= .lwip
LWIP_SRCS  = $(addprefix $(LWIP)/src/,$(addprefix core/,def.c inet_chksum.c init.c ip.c mem.c memp.c netif.c \
	pbuf.c stats.c tcp.c tcp_in.c tcp_out.c timeouts.c) $(addprefix core/ipv4/,icmp.c ip4.c ip4_addr.c))
TCP_DIR    = examples/stm32f446_tcp

$(LWIP)/version: tools/get-lwip.sh
	tools/get-lwip.sh $(LWIP)
	touch $@

# The server in examples/lwip with the real lwIP on the PC, with address and undefined-behaviour checks.
test-lwip: $(LWIP)/version | $(BUILD_DIR)
	$(CC) $(CFLAGS) -fsanitize=address,undefined -fno-sanitize-recover=all -DMEM_ALIGNMENT=8 \
		-DMEMP_NUM_TCP_PCB=11 -DLWIP_STATS=1 $(INCLUDES) -Iexamples/lwip -Itest/lwip -I$(TCP_DIR) \
		-isystem $(LWIP)/src/include test/lwip/test_modbus_lwip.c examples/lwip/modbus_lwip.c \
		$(UNITY_SRC) $(LIB_SRCS) $(LWIP_SRCS) -o $(BUILD_DIR)/test_modbus_lwip
	$(BUILD_DIR)/test_modbus_lwip

# Modbus TCP for the Nucleo-F446RE, and its test on the emulated board. The test needs Linux and root,
# because it creates a network interface.
TCP_BOARD_SRCS = $(TCP_DIR)/main.c examples/lwip/modbus_lwip.c examples/stm32f446/startup.c
TCP_BOARD_ELF  = $(BUILD_DIR)/modbus_tcp_f446re.elf

$(TCP_BOARD_ELF): $(TCP_BOARD_SRCS) $(LIB_SRCS) $(LWIP)/version $(wildcard include/*.h examples/lwip/*.h \
		$(TCP_DIR)/*.h $(TCP_DIR)/arch/*.h) examples/stm32f446/stm32f446re.ld | $(BUILD_DIR)
	arm-none-eabi-gcc -std=c99 -mcpu=cortex-m4 -mthumb -Os -g -Wall -Wextra -Wpedantic -Wshadow -Werror \
		-Iinclude -Iexamples/lwip -I$(TCP_DIR) -isystem $(LWIP)/src/include \
		-ffunction-sections -fdata-sections -nostartfiles --specs=nano.specs \
		-T examples/stm32f446/stm32f446re.ld -Wl,--gc-sections $(TCP_BOARD_SRCS) $(LIB_SRCS) \
		$(LWIP_SRCS) $(LWIP)/src/netif/slipif.c -o $@
	arm-none-eabi-size $@

tcp-board: $(TCP_BOARD_ELF)

test-tcp-board: $(TCP_BOARD_ELF) $(RENODE)/version
	PATH="$(abspath $(RENODE))/python/bin:$$PATH" test/board/run_tcp.sh $(RENODE)/app/renode $(TCP_BOARD_ELF)

# The startup code compares addresses that the linker script defines. cppcheck has no AVR headers, so
# it does not know PROGMEM. The Arduino job compiles and runs the code for AVR.
lint: $(LWIP)/version
	cppcheck --enable=warning,performance,portability --error-exitcode=1 --inline-suppr -q -U__AVR__ \
		--suppress=comparePointers:examples/stm32f446/startup.c --suppress='*:$(LWIP)/*' \
		-Iinclude -Iexamples/lwip -I$(TCP_DIR) -I$(LWIP)/src/include src examples/stm32f446 \
		examples/lwip examples/stm32f446_tcp

clean:
	rm -rf $(BUILD_DIR)
