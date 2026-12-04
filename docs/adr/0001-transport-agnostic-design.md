# ADR-0001: Transport-agnostic design via a function-pointer vtable

## Status
Accepted

## Context
A Modbus RTU slave library that is useful across many embedded
projects cannot assume a specific MCU, UART peripheral, or RTOS. Target
platforms range from an 8-bit AVR with a bare polling loop to a 32-bit
Cortex-M running FreeRTOS, each with a different UART driver API,
different interrupt model, and different timer peripherals for
measuring the Modbus inter-frame silence.

## Decision
The core protocol engine (`modbus_slave.c`) never calls a hardware or
OS API directly. Instead, the application supplies a small
`modbus_transport_t` struct of two function pointers
(`transmit`, `get_time_us`) plus an opaque `ctx` pointer, at
`modbus_slave_init()` time. All I/O and timing flows through this
vtable. A POSIX PTY-backed implementation
(`examples/pty_demo/pty_transport.c`) exists purely to drive the
example/test suite end-to-end on a development machine; it is
explicitly documented as a test harness, not a production transport.

## Consequences
- Porting to a new MCU is implementing exactly these two callbacks
  (see [porting-guide.md](../porting-guide.md)); zero lines in `src/`
  change.
- The library can run multiple independent slave instances
  (e.g. bridging two serial ports) by constructing two
  `modbus_transport_t` vtables with different `ctx` pointers, with no
  shared mutable state between them.
- The engine can be unit-tested on a host machine with a fully
  deterministic, software-controlled fake clock (`test/mock_transport.c`),
  which is what makes the inter-frame-silence timing tests in
  `test/test_framing.c` fast and non-flaky instead of depending on real
  `sleep()` calls.
- The cost is one extra level of indirection (a function pointer call)
  per transmitted frame and per timing check -- negligible next to a
  Modbus RTU frame's multi-millisecond transmission time, so there is
  no meaningful runtime cost to this portability.
