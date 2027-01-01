# Changelog

All notable changes to this project are documented in this file.
The format loosely follows [Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added
- The library works in the Arduino IDE and PlatformIO: `library.properties`, `library.json`, and the sketch
  `examples/arduino_rtu_slave`. CI runs the sketch on a simulated Arduino Uno.
- `examples/lwip`: a Modbus TCP server for lwIP 2.1 or newer. A client that sends faster than it reads
  is slowed down, not cut off. `make test-lwip` tests it on the PC.
- `examples/stm32f446_tcp`: that server on a Nucleo-F446RE without an RTOS, with IP over the USB serial
  port. `make test-tcp-board` tests it on the emulated board.

### Changed
- A CMake project that includes this one gets only the library. The tests, the examples, `-Werror` and the
  Debug build type now apply only when this project is built on its own.
- Store Modbus CRC16 lookup table in Flash (`PROGMEM`) on AVR targets to save RAM.

### Fixed
- The scripts run in a clone on Windows. Git changed their line endings.

### Security
- The [OpenSSF Scorecard](https://scorecard.dev) rates the protection of this repository every week, and the README shows the result.
- Release files come with their signed build record. `gh attestation verify FILE --bundle modbus-rtu-slave-lib.intoto.jsonl --repo embedded26/modbus-rtu-slave-lib` checks a file without asking GitHub for the record.

## [3.2.0] - 2026-12-30

### Added
- Function code 0x16, Mask Write Register, on RTU and TCP.
- Function code 0x17, Read/Write Multiple Registers, on RTU and TCP. The write comes before the read,
  and a request with a wrong read range writes nothing.

## [3.1.0] - 2026-12-30

### Added
- Modbus TCP: `modbus_tcp.h` serves the register map on TCP connections. It works with any
  network stack, and RTU and TCP can share one map.
- `modbus_tcp_demo`, an example server for several clients on POSIX sockets. CI tests it with pymodbus.

### Changed
- The function codes moved from `src/modbus_slave.c` to `src/modbus_pdu.c`, which RTU and TCP share.
  A project that lists the source files itself must add `src/modbus_pdu.c`, and `src/modbus_tcp.c` for TCP.
  The behaviour and the API of the RTU slave are unchanged.

## [3.0.0] - 2026-12-30

### Added
- An example for the STM32F446 with interrupt reception and RS-485 driver control.
  `make test-board` runs it on an emulated Nucleo-F446RE, also against pymodbus, and CI does too. The tests include a reset in the middle of a request.
- A random-input test that compares every response with a model of the
  protocol, and `make sanitize`, `fuzz`, `lint`, `coverage` and `arm`, all run in CI.
- `modbus_slave_set_strict_gap()` discards frames with more than 1.5 characters of
  silence between two bytes, as the specification requires. It is off by default,
  because it needs a port that delivers each byte at once.
- `stat_frames_missed` counts frames that a newer one replaced before `modbus_slave_poll()` ran.
- A release workflow that builds and signs everything for a version and leaves a draft, which a person reads and publishes. It can be rehearsed.
- CodeQL and a check of new dependencies on every pull request.
- Issue forms, also for results on real hardware, and release notes in `docs/releases/`.

### Fixed
- When `modbus_slave_poll()` was held up while the bus went on, the waiting frame and the
  next one were joined and both lost. The newest request is now answered.
- `modbus_slave_init(&slave, &slave.config)` restarts the slave. It used to clear its own
  configuration and then divide by the baud rate it had just set to zero.
- A register or coil map with more than 256 blocks no longer hides the blocks after that.

## [0.1.0] - 2026-12-28
First tagged release.

### Fixed
- `modbus_slave_poll()` no longer drops a frame when the receive interrupt runs during
  the call, and bytes that arrive while a request is processed cannot change it.
- The header no longer describes `modbus_slave_poll_byte()`, which does not exist.

### Added
- Core Modbus RTU slave protocol engine (`modbus_slave.c/.h`) with an
  explicit frame-reception state machine (idle -> receiving ->
  processing -> responding), driven via
  `modbus_slave_on_byte_received()` / `modbus_slave_poll()`.
- Function codes 0x01 (Read Coils), 0x02 (Read Discrete Inputs), 0x03
  (Read Holding Registers), 0x04 (Read Input Registers), 0x05 (Write
  Single Coil), 0x06 (Write Single Register), 0x0F (Write Multiple
  Coils), 0x10 (Write Multiple Registers), plus Modbus exception
  responses (Illegal Function, Illegal Data Address, Illegal Data
  Value, Slave Device Failure).
- Broadcast address (0) handling: requests are processed, no response
  is sent.
- Table-driven CRC16 (Modbus polynomial 0xA001) implementation
  (`modbus_crc.c/.h`), verified against published Modbus CRC16 test
  vectors.
- Transport abstraction (`modbus_transport.h`): a small vtable of
  `transmit` / `get_time_us` function pointers, with no library code
  touching any UART or hardware peripheral directly.
- Static, no-malloc register/coil map (`modbus_regmap.c/.h`) with
  per-block read-only flags, write-validation hooks, and value-changed
  notification hooks.
- CMake build (static library + CTest-registered unit tests + examples)
  and an equivalent plain Makefile for environments without CMake.
- Minimal, self-contained Unity-style C test micro-framework vendored
  in `third_party/unity/` (no network fetch required).
- Unit test suite covering CRC vectors, frame parsing edge cases
  (truncated/malformed/oversized frames, CRC errors, address mismatch,
  broadcast), every function code's happy path and exception paths,
  and register-map validation/change-notification/atomicity behavior.
- POSIX pseudo-terminal (PTY) test transport and an example simulated
  device (temperature/humidity sensor + 2 relay outputs), runnable
  end-to-end against an external Python `pymodbus`-based test-master
  script.
- Full documentation set under `docs/`: architecture, low-level
  design, API reference, porting guide, testing guide, security notes,
  and three architecture decision records.
