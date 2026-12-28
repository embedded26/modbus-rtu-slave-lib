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
  the request being executed.
- **`test_function_codes.c`**: happy path and exception path(s) for
  every one of 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10,
  including out-of-range addresses, zero/over-limit quantities, bad
  coil wire values, write-validator rejection, writes to read-only
  blocks, bad byte-count fields, and -- importantly -- that a rejected
  multi-register/multi-coil write has **zero** partial side effects.
- **`test_regmap.c`**: reads within one block, reads spanning two
  perfectly contiguous blocks, reads spanning a real gap between
  blocks (must fail), reads of a completely unmapped address,
  read-only rejection, and coil bit-packing correctness.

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
