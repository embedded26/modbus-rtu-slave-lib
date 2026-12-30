# Low-Level Design

## Frame reception state machine

The engine's only timing dependency is detecting the Modbus RTU
inter-frame silence (3.5 character times); everything else is
event-driven. The state machine lives entirely inside one
`modbus_slave_t` instance (no global state):

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> RECEIVING: on_byte_received()
    RECEIVING --> RECEIVING: on_byte_received()\n(resets the silence timer)
    RECEIVING --> PROCESSING: poll() sees elapsed >= t3.5
    PROCESSING --> IDLE: frame handled\n(response sent, or silently discarded)
    note right of PROCESSING
        CRC check -> address check ->
        function-code dispatch -> response build
        all happen synchronously inside one
        poll() call, before returning to IDLE.
    end note
```

`modbus_slave_on_byte_received()` is safe to call from a UART RX
interrupt handler: it only appends a byte to a fixed-size buffer,
records a timestamp, and sets a state field -- no blocking, no
allocation, bounded work. `modbus_slave_poll()` is expected to be
called frequently from the main loop (or a periodic timer); it is a
no-op unless the configured silence period has elapsed since the last
received byte.

### Receive interrupt against poll()

The receive interrupt may preempt `modbus_slave_poll()` at any point on
the same core. No lock is needed, because `state` decides who owns the
receive buffer: the interrupt in `IDLE` and `RECEIVING`, `poll()` in
`PROCESSING` and `RESPONDING`. The handover works as follows:

1. `poll()` reads the byte count and the last byte's time, and only then
   the clock. In the opposite order, a byte arriving in between is newer
   than the clock value, the unsigned difference wraps, and the partial
   frame is dropped as if the bus had been silent.
2. When the silence has elapsed, `poll()` sets `PROCESSING`, which makes
   the interrupt ignore further bytes, and compares the count and time
   again. If a byte arrived in the meantime it returns to `RECEIVING`.
3. After the response, `poll()` clears the buffer and sets `IDLE` last.

Bytes that arrive in `PROCESSING` or `RESPONDING` are ignored. RTU is
half-duplex, so they are noise, an echo of the slave's own response, or a
master that did not wait. Storing them would overwrite a request whose
CRC has already been checked.

### When poll() is late

A flash erase or a slow task can hold up `poll()` while the bus goes on. If
a byte arrives after a frame's worth of silence and the buffer holds a whole
frame (its CRC is right), the byte starts a new frame and
`stat_frames_missed` goes up. Otherwise the two would be joined, fail the
CRC, and a request that could still be answered would be lost. Without a whole frame in
the buffer the byte is appended, because a port with a FIFO or DMA may
deliver one frame in pieces.

### Timing calculation

Per the Modbus over Serial Line specification, the inter-character
timeout is 1.5 character times and the inter-frame timeout is 3.5
character times, where one character time depends on baud rate and
frame bits (start + data + parity + stop). Above 19200 bps, the spec
fixes these at 750 us / 1750 us rather than continuing to shrink them.
`modbus_slave_init()` computes both thresholds once from
`baud_rate`/`bits_per_char` and stores them in the instance so no
floating-point or division happens on the hot path.

A frame ends after 3.5 characters of silence. The specification also wants
a frame discarded if more than 1.5 characters of silence pass between two
of its bytes. `modbus_slave_set_strict_gap(&slave, 1)` turns that on. It is
off by default, because it needs a port that delivers every byte at once:
with a receive FIFO, DMA or a slow polling loop, the measured gap says
nothing about the wire, and valid frames would be lost. The CRC check
applies in both cases. `stat_gap_errors` counts the discarded frames.

## Frame format

```mermaid
packet-beta
0-7: "Address (1 byte)"
8-15: "Function code (1 byte)"
16-23: "Data byte 0"
24-31: "..."
32-39: "Data byte N"
40-47: "CRC low byte"
48-55: "CRC high byte"
```

- **Address**: 0 = broadcast (processed, no response), 1-247 = unicast
  slave address, 248-255 = reserved (never matched).
- **Function code**: see `modbus_function_code_t` in `modbus_slave.h`.
  The high bit (0x80) is never set in a request; the engine sets it in
  a response to signal an exception.
- **Data**: function-code specific; see [api.md](api.md) for each
  function code's exact request/response layout.
- **CRC**: computed over Address + Function code + Data (i.e.
  everything except the CRC field itself), transmitted low byte first.

## Dispatch pipeline (internal to `process_pending_frame()`)

```mermaid
flowchart TD
    A[Frame silence-terminated] --> B{len >= 4 and len <= MAX?}
    B -- no --> DROP1[Discard, no response]
    B -- yes --> C[Compute CRC over len-2 bytes]
    C --> D{CRC matches last 2 bytes?}
    D -- no --> DROP2[Discard, no response]
    D -- yes --> E{address == self or 0?}
    E -- no --> DROP3[Discard, no response]
    E -- yes --> F[modbus_pdu_dispatch: function-code handler]
    F --> G{Handler succeeded?}
    G -- yes --> H{address == 0 broadcast?}
    G -- no --> I[Build exception response]
    H -- yes --> J[Apply only, no transmit]
    H -- no --> K[Transmit success response]
    I --> L{address == 0 broadcast?}
    L -- yes --> J
    L -- no --> M[Transmit exception response]
```

## Modbus TCP

Every message starts with a header, all fields high byte first:

| Bytes | Field | Request | Response |
|---|---|---|---|
| 0-1 | Transaction identifier | chosen by the client | copied |
| 2-3 | Protocol identifier | 0 | 0 |
| 4-5 | Length | number of bytes that follow, 2 to 254 | set |
| 6 | Unit identifier | usually 255, 0 or 1 | copied |
| 7- | PDU | function code and data | as on RTU |

There is no CRC and no timing. TCP is a stream, so one read can return part
of a request or several. `modbus_tcp_receive()` therefore collects bytes in
two steps: the first 6, which contain the length, and then as many as the
length says.

```mermaid
flowchart TD
    A[Bytes from the connection] --> B{6 bytes held?}
    B -- no --> W[Wait for more]
    B -- yes --> C{Length 2 to 254?}
    C -- no --> X[Ask to close the connection]
    C -- yes --> D{Message complete?}
    D -- no --> W
    D -- yes --> E{Protocol 0?}
    E -- no --> S[Skip the message]
    E -- yes --> F[modbus_pdu_dispatch, send response]
    F -- send failed --> X
    F -- sent --> A
    S --> A
```

- **The length is checked before anything behind it is stored**, so a message
  always fits into the 260-byte buffer.
- **A bad length ends the connection.** The guide does not say what to do.
  Skipping up to 65535 bytes, or searching for something that looks like a
  header, could execute data as a request.
- **The unit identifier is copied and not checked.** A TCP server is addressed
  by its IP address, and the guide lets clients send 255 or 0. Many send 1.
- **Requests are executed one after the other**, in the order of arrival, so
  the "server busy" exception is never needed.
- **`modbus_tcp_conn_t` has two 260-byte buffers**, about 560 bytes for each
  connection.

## Design decisions with observable consequences

These are deliberate, documented choices (also called out as comments
in `src/`), because they affect what a test or an
integrator should expect:

1. **A structurally unparseable frame gets no response at all**, not an
   exception. This covers: too short to contain address+function+CRC,
   CRC mismatch, and address mismatch. A real RTU bus has line noise and
   collisions; responding to noise would itself be noise. This matches
   standard RTU slave behavior and is what lets a master's own timeout/
   retry logic work correctly.
2. **A frame that *is* parseable (good CRC, right address) but whose
   PDU length doesn't match what its function code requires** (e.g. a
   "Read Holding Registers" request missing its quantity field) *does*
   get an `ILLEGAL_DATA_VALUE` exception. At that point we know the
   frame was meant for us and wasn't corrupted in transit, so silence
   would just make the master wait out a full timeout for no reason.
3. **Read-only register-map blocks reject writes with
   `ILLEGAL_DATA_ADDRESS`**, not `ILLEGAL_DATA_VALUE`. This matches how
   most commercial Modbus stacks treat a write to a read-only location:
   conceptually, that address isn't "writable address space" at all.
4. **Multi-register and multi-coil writes (0x10 / 0x0F) validate every
   target location before applying any of them.** `modbus_regmap_write_registers()`
   and `modbus_regmap_write_coils()` run a full validation pass first;
   only if every single write would succeed does a second pass actually
   mutate storage. A write that is rejected partway through therefore
   has zero side effects, which is what an application's "atomic
   setpoint update" almost always wants.
5. **Read/Write Multiple Registers (0x17) changes nothing unless it can also
   answer.** The specification says that the write comes before the read. The
   handler therefore reads the requested range once to find out whether it is
   mapped, then writes, then reads again for the answer. Without the first
   read, a bad read address would give an exception after the write had already
   been applied, and the master could not tell.
6. **Mask Write Register (0x16) is one read and one write of the register.**
   Both happen in the same call, so no other request can come in between. If
   an interrupt of the application changes the same register, the application
   must guard it, as for every other write.
7. **No heap, no recursion, bounded loops everywhere.** The worst-case
   loop bound in any function is a compile-time constant (`MODBUS_RTU_MAX_ADU_SIZE`,
   `MODBUS_MAX_READ_REGISTERS`, a block-count array length, etc.), which
   is what makes worst-case execution time analyzable on a bare-metal
   target -- see [ADR-0002](adr/0002-static-register-map-no-malloc.md).

## Buffer sizing

`modbus_slave_t` embeds two `MODBUS_RTU_MAX_ADU_SIZE` (256-byte) arrays
(`rx_buf`, `tx_buf`) plus the register-map pointers and a handful of
scalars -- on the order of 550-600 bytes per instance on a typical
32-bit target. This is deliberately a compile-time-sized struct with no
indirection to a heap allocation, so its size is knowable from
`sizeof(modbus_slave_t)` at compile time and it can be placed in `.bss`
or a linker-defined RAM region on an MCU with no OS.
