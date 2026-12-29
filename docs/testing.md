# Testing

## Layers of verification

```mermaid
flowchart TB
    A[test_crc.c<br/>CRC16 vs published vectors] --> D[ctest]
    B[test_regmap.c<br/>register/coil accessors, gaps, atomicity] --> D
    C[test_framing.c<br/>state machine edge cases] --> D
    E[test_function_codes.c<br/>every FC: happy path + exceptions] --> D
    D --> F[examples/pty_demo + modbus_master_test.py<br/>real byte-level end-to-end proof]
```

A fifth program, `fuzz_slave.c`, feeds random frames to the engine and
compares every answer with a model.

Layers 1-4 are pure unit tests: no I/O, no real time, no external
process. Layer 5 is an external, black-box proof that the compiled
binary produces byte-correct RTU frames when driven by an independent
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
  every one of 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10,
  including out-of-range addresses, zero/over-limit quantities, bad
  coil wire values, write-validator rejection, writes to read-only
  blocks, bad byte-count fields, and -- importantly -- that a rejected
  multi-register/multi-coil write has **zero** partial side effects.
- **`test_regmap.c`**: reads within one block, reads spanning two
  perfectly contiguous blocks, reads spanning a real gap between
  blocks (must fail), reads of a completely unmapped address,
  read-only rejection, coil bit-packing, the old and new value given to a
  change callback, and refused coil writes that must change nothing.
- `make coverage` measures how much of `src/` these tests run and fails
  below 95 percent of the lines.

- **`fuzz_slave.c`**: random frames, most of them near the limits of the
  register map. A model, written from the Modbus specification without
  using the library's code, predicts each response byte by byte and every
  stored value. Guard words around the storage show out-of-bounds writes.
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

## End-to-end proof (PTY + pymodbus)

```sh
cmake -B build && cmake --build build
./build/examples/modbus_pty_demo &
# prints: MODBUS_PTY_PATH=/dev/pts/N
pip install -r examples/tools/requirements.txt
python3 examples/tools/modbus_master_test.py /dev/pts/N
```

`examples/tools/modbus_master_test.py` is a thin `pymodbus`-based
Modbus RTU *master* used purely as an external validation tool (it is
not part of the C library or its build). It connects to the PTY slave
path the demo prints, and checks:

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

This is also run in CI (see `.github/workflows/ci.yml`, job
`pty-end-to-end`) on every push and pull request.

## Mermaid diagram validation

Every `docs/*.md` and `docs/adr/*.md` Mermaid code block in this
repository is rendered with `mermaid-cli` (`mmdc`) as part of the
documentation review process, using the same
`portfolio/_tools/check_mermaid.py` script used by the other projects
in this portfolio, to catch typos that would otherwise silently break
rendering on GitHub.
