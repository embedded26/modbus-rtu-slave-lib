# ADR-0005: lwIP server on the raw interface, with SLIP on the example board

## Status
Accepted

## Context
A user asked for Modbus TCP with lwIP on an STM32. `modbus_tcp_receive()` answers
every request at once through `send()`, and closes the connection if `send()`
cannot take the answer. An answer can be 20 times as long as its request, so a
client that sends many requests in a row fills the send buffer and would be cut
off, although it did nothing wrong.

lwIP has three interfaces. The raw one works with and without an RTOS, the
other two need one. The example board, a Nucleo-F446RE, has no Ethernet.

## Decision
- `examples/lwip/modbus_lwip.c` uses the raw interface and contains nothing about the hardware.
- It passes received data on in pieces of 8 bytes, the length of the shortest
  message. A piece therefore causes one answer at most, and is passed on only when the
  longest answer fits. Data that waits stays in the TCP window, so the
  client slows down by itself. The library did not have to change.
- One client holds two received segments at most. Further ones are refused and sent
  again by the client, so no client can use up the buffers.
- On the example board, IP runs over the USB serial port with lwIP's own SLIP interface.
- lwIP is fetched at a fixed commit and is not copied into this repository.
  Only the targets that use it need the network, so ADR-0003 still holds.

## Alternatives
- **A `send()` that queues in memory of its own.** It would need about 4 kB for each client and
  still be full at some point.
- **A new library function that reports "busy".** It would add a state to every
  user's code for something that 8-byte pieces solve outside.
- **An Ethernet driver for a larger STM32.** It could not be tested on the board
  at hand, and most users already have the driver of their chip's vendor.

## Consequences
- The same server file runs on Ethernet and under an RTOS, but this has not been tested.
- SLIP has no checksum. The checksums of IP and TCP find damaged packets.
- The PC needs `slip_bridge.py`, which runs on Linux or in WSL 2.
