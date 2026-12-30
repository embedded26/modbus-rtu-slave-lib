# ADR-0004: Modbus TCP as a second front end, without sockets

## Status
Accepted

## Context
A user asked for Modbus TCP. Its requests are the same as on a serial line, but
the framing has nothing in common with RTU: a header with a length instead of
an address, a CRC and silence on the line. Network stacks differ even
more than UARTs: lwIP has a callback and a socket interface, some Ethernet
chips have TCP in hardware, and a PC has POSIX sockets.

## Decision
- The function codes move out of `modbus_slave.c` into the internal module
  `modbus_pdu.c`. `modbus_slave.c` (RTU) and `modbus_tcp.c` both call it.
- `modbus_tcp.c` handles the byte stream of one connection. It gets received
  bytes from the application and sends through a callback. It does not
  accept, close, wait or read a clock.
- `modbus_tcp.c` is written from the "MODBUS Messaging on TCP/IP
  Implementation Guide" V1.0b, not ported from another project, so the
  licence of this library stays clear.

## Alternatives
- **Make `modbus_slave_t` handle both.** It would carry a baud rate, silence
  times and a CRC that TCP does not have, and every RTU user would pay for
  the TCP code.
- **Include a socket server.** It would fit one kind of network stack and
  bring an operating system into `src/`. It is an example instead.

## Consequences
- One register map can serve RTU and TCP at the same time. The application must
  not use it from two tasks at once without a lock.
- The application must limit connections and find dead ones itself. The
  [porting guide](../porting-guide.md#modbus-tcp) lists what to do.
- The public RTU API is unchanged. Projects that list the source files
  themselves must add `src/modbus_pdu.c`.
- RTU-only firmware does not contain the TCP code if it is linked from the
  static library or with `--gc-sections`.
