# Testing

## Layers of verification

```mermaid
flowchart TB
    A[test_crc.c<br/>CRC16 vs published vectors] --> D[ctest]
    B[test_regmap.c<br/>register/coil accessors, gaps, atomicity] --> D
    C[test_framing.c<br/>state machine edge cases] --> D
    E[test_function_codes.c<br/>every FC: happy path + exceptions] --> D
    G[test_tcp.c<br/>TCP stream, header, closing] --> D
    D --> F[RTU and TCP demos + modbus_master_test.py<br/>real byte-level end-to-end proof]
```

A fifth program, `fuzz_slave.c`, feeds random frames to the engine and
compares every answer with a model.

The programs in `test/` are pure unit tests: no I/O, no real time, no external
process. The last layer is an external, black-box proof that the compiled
binaries produce byte-correct responses when driven by an independent
Modbus master implementation (`pymodbus`).

## Running the unit tests

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

or, without CMake:

```sh
make test
```

Each `test/test_*.c` file is its own executable with its own `main()`
(built on the minimal Unity-style harness in `third_party/unity/`), so
CTest reports pass/fail per file; each file's own `RUN_TEST` output
additionally reports pass/fail per individual test case.

## What's covered

- **`test_crc.c`**: CRC16 against several worked examples commonly
  used in Modbus application notes/tutorials (e.g. the classic
  `01 03 00 00 00 0A -> CRC C5 CD` and `11 01 00 13 00 25 -> CRC 0E 84`
  vectors), plus incremental-vs-bulk equivalence and a sanity check
  that a single corrupted byte changes the CRC.
- **`test_framing.c`**: a valid unicast request gets a response;
  broadcast (address 0) is applied but produces no response; a frame
  addressed to a different slave is silently ignored; a bad CRC is
  silently ignored; a too-short (unparseable) frame is silently
  ignored; a structurally valid but truncated PDU gets
  `ILLEGAL_DATA_VALUE`; an unknown function code gets
  `ILLEGAL_FUNCTION`; bytes arriving with gaps *shorter* than the
  inter-frame silence threshold are correctly treated as one frame
  (not prematurely processed); an oversized frame is discarded; state
  returns to `IDLE` after processing; bytes delivered from inside `poll()`,
  as a receive interrupt would, neither end the current frame nor change
  the request being executed; with the strict gap on, a silence of exactly
  1.5 characters is accepted and one microsecond more is not; after a late
  `poll()` the newest request is answered, and a frame delivered in pieces
  is still one frame.
- **`test_function_codes.c`**: happy path and exception path(s) for
  every one of 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10, 0x16, 0x17,
  including out-of-range addresses, zero/over-limit quantities, bad
  coil wire values, write-validator rejection, writes to read-only
  blocks, bad byte-count fields, and -- importantly -- that a rejected
  multi-register/multi-coil write has **zero** partial side effects. 0x16 is
  checked with the example of the specification, and 0x17 must write before it
  reads and write nothing if the read range is wrong.
- **`test_regmap.c`**: reads within one block, reads spanning two
  perfectly contiguous blocks, reads spanning a real gap between
  blocks (must fail), reads of a completely unmapped address,
  read-only rejection, coil bit-packing, the old and new value given to a
  change callback, and refused coil writes that must change nothing.
- **`test_tcp.c`**: the header of the response for every unit identifier; a
  request cut at every position; several requests in one piece; the shortest
  and the longest message; 0x17 with the most registers it allows; another protocol is skipped; an impossible length
  and a failed `send()` end the connection; RTU and TCP on one map.
- `make coverage` measures how much of `src/` these tests run and fails
  below 95 percent of the lines.

- **`fuzz_slave.c`**: random frames, most of them near the limits of the
  register map. A model, written from the Modbus specification without
  using the library's code, predicts each response byte by byte and every
  stored value. A third of the records go through a TCP connection in pieces of
  different sizes, some with a damaged header. Guard words around the storage show out-of-bounds writes.
  `make test` checks 200,000 frames with a fixed seed.

## Robustness checks

| Command | What it does | Needs |
|---|---|---|
| `make sanitize` | All tests with address and undefined-behaviour checks | gcc or clang |
| `make fuzz` | Coverage-guided fuzzing for `FUZZ_SECONDS` (60) with the same model | clang |
| `make lint` | Static analysis | cppcheck |
| `make arm` | Builds for Cortex-M0 and Cortex-M4 and prints the size | arm-none-eabi-gcc |

CI runs all four.

## On an emulated STM32F446

`make test-board` runs the firmware in `examples/stm32f446` on an emulated
Nucleo-F446RE. The emulator executes the ARM instructions of the ELF file and
models the chip's registers, interrupts and timers.
`test/board/modbus_f446re.robot` checks:

- every request arrives byte by byte through the USART1 interrupt, with the
  573 us per byte of a real 19200 baud line;
- the answer comes after 3.5 characters of silence and not before; a shorter
  pause keeps a frame together and a longer one splits it;
- the RS-485 driver is on for every byte sent, and off otherwise;
- wrong checksums, other addresses, broadcasts and frames over 256 bytes;
- a reset in the middle of a request leaves the RS-485 driver off, and the next request
  gets its answer;
- a coil switches the LED pin, and the button pin is read as a discrete input.

Then the pymodbus master from the next section talks to the same emulated board.

The emulator does not show voltage levels, noise, the reflections and the bias of
an RS-485 line, parity and framing errors, the tolerance of the internal
oscillator, or the exact time that code takes. It also sends a whole answer at
once, so the length of the last stop bit against the driver-enable pin needs an
oscilloscope on a board. **The library has not been run on a physical board yet.**

## On a simulated Arduino Uno

CI compiles `examples/arduino_rtu_slave` with the Arduino tools and runs it on a simulated ATmega328P.
`test/arduino/check_sketch.py` then talks to it with pymodbus: reads, writes, a refused value, and 100
requests in a row. The RS-485 driver pin must be high for every byte sent.

```sh
arduino-cli compile --fqbn arduino:avr:uno --library . --output-dir build-uno examples/arduino_rtu_slave
test/arduino/run_uno.sh build-uno/arduino_rtu_slave.ino.elf   # needs libsimavr-dev and libelf-dev
```

The same script checks a real Uno on its USB port. CI also compiles the sketch for the Mega, the ESP32 and the
Nucleo-F446RE, but does not run it there.

## End-to-end proof (pymodbus)

```sh
cmake -B build && cmake --build build
./build/examples/modbus_pty_demo &
# prints: MODBUS_PTY_PATH=/dev/pts/N
pip install -r examples/tools/requirements.txt
python3 examples/tools/modbus_master_test.py /dev/pts/N

./build/examples/modbus_tcp_demo &
# prints: MODBUS_TCP_LISTENING=127.0.0.1:1502
python3 examples/tools/modbus_master_test.py 127.0.0.1:1502
```

`examples/tools/modbus_master_test.py` is a thin `pymodbus`-based
Modbus *master* used purely as an external validation tool (it is
not part of the C library or its build). It connects to the PTY slave
path or the TCP address that the demo prints, and checks:

1. Read Holding Registers returns the device's real default values.
2. Write Single Register followed by Read Holding Registers reflects
   the new value.
3. Write Single Register of a value the application's validation hook
   rejects (out of range) returns a Modbus exception, not success.
4. Read Input Registers (simulated temperature/humidity) succeeds.
5. Write Single Coil + Read Coils round-trips correctly.
6. Write Multiple Registers + re-read round-trips correctly.
7. Read Holding Registers at a deliberately out-of-range address
   returns `ILLEGAL_DATA_ADDRESS` (exception code 2).
8. Mask Write Register changes only the bits that the masks select.
9. Read/Write Multiple Registers returns the value it has just written.

On TCP it also uses plain sockets for what pymodbus does not send:

10. Three requests in two pieces are answered in order.
11. An impossible length closes the connection.
12. A fifth client replaces the connection that was unused for the longest
    time, and the others go on.

This server runs on Linux. The next section is about the one for microcontrollers.

This is also run in CI (see `.github/workflows/ci.yml`, job
`pty-end-to-end`) on every push and pull request.

## Modbus TCP with lwIP

`make test-lwip` runs the server in `examples/lwip` with the real lwIP on the PC.
Clients and server talk over a simulated wire, and time is a variable, so hours pass in
milliseconds. The tests use the lwIP options of the firmware and cover:

- a client that sends 70 requests without reading: it is slowed down, not cut off,
  and gets every answer;
- a client that closes its side, or sends an impossible length: the answers
  to its good requests still arrive;
- vanished, silent and resetting clients, one client too many, half-open connections,
  a full heap, and 20 percent of all packets lost;
- after each test, no memory of lwIP is still in use.

`sudo make test-tcp-board` runs `examples/stm32f446_tcp` on the emulated Nucleo-F446RE. The PC
reaches it over `slip_bridge.py` and a network interface, the same way as a real
board. The test sends pings without a gap, runs the pymodbus master from above and four clients at
full speed, puts noise on the line, and stops the program to see the watchdog
start it again.

Not covered: a real board, Ethernet, and an RTOS. The emulator sends without delay,
although a real line takes 87 us for each byte.
