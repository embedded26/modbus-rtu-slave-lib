# Porting Guide

This library compiles against nothing but `<stdint.h>`, `<stddef.h>`,
and `<string.h>` (for `memset`/`memcpy`/`memcmp`). Porting the RTU slave
to a new target means implementing exactly one thing: a `modbus_transport_t`.
For Modbus TCP, only step 2 and [the last section](#modbus-tcp) apply.

## Step 1: Implement the transport

```c
typedef struct modbus_transport_s {
    int (*transmit)(void *ctx, const uint8_t *data, size_t len);
    uint32_t (*get_time_us)(void *ctx);
    void *ctx;
} modbus_transport_t;
```

### `transmit()`

Must send `len` bytes over the RS-485/UART link, in order, with no
inserted gaps that would look like inter-frame silence to another
device on the bus. Two implementation styles work:

- **Blocking**: write bytes into the UART data register/FIFO one at a
  time, polling a "transmit buffer empty" flag. Simple, and fine for a
  slave device (the response is short and the master is waiting for
  it anyway).
- **Interrupt/DMA-driven**: kick off a DMA transfer or fill a ring
  buffer serviced by a TX-empty interrupt, and return immediately. The
  engine only ever has one response in flight at a time (it is called
  synchronously from `modbus_slave_poll()`), so no additional locking
  is required on the library side.

If using RS-485, `transmit()` (or a wrapper around it) is also the
right place to assert a driver-enable (DE) GPIO before sending and
de-assert it after the last byte has physically left the shift
register (not just left the FIFO) -- see your UART's "transmission
complete" flag, distinct from "transmit buffer empty".

### `get_time_us()`

Must return a free-running, monotonically increasing microsecond
counter. It does not need to be wall-clock accurate or survive resets;
it only needs to measure the handful of milliseconds between
consecutive bytes of one frame. Typical sources:

- A hardware timer peripheral configured to count microseconds,
  read directly. It must cover the full 32 bits: extend a 16-bit timer in
  its overflow interrupt.
- A systick/RTOS tick counter, multiplied up to microseconds if the
  tick period is coarser (make sure the resulting resolution is still
  well under one character time at your baud rate -- at 115200 bps
  one character time is under 100 us).

The engine only ever subtracts two nearby samples
(`now - last_byte_time_us`), and that subtraction is done in unsigned
32-bit arithmetic, so wraparound of the counter every ~71 minutes is
handled correctly and requires no special casing in the port.

### `ctx`

An opaque pointer forwarded to both callbacks -- typically a pointer to
a struct holding your UART peripheral handle/base address. May be
`NULL` if your port has no per-instance state (e.g. a single global
UART).

## Step 2: Describe your register/coil map

Declare `static` storage arrays and block tables (see
[api.md](api.md) for the exact struct layouts and
`examples/pty_demo/demo_device.c` for a worked example), and assemble
them into one `modbus_regmap_t`.

## Step 3: Initialize and drive the engine

```c
modbus_slave_t slave;
modbus_slave_config_t cfg = {
    .slave_address = 5,
    .regmap = &my_regmap,
    .transport = my_transport,
    .baud_rate = 9600,
    .bits_per_char = 11,  /* 1 start + 8 data + 1 parity + 1 stop */
};
modbus_slave_init(&slave, &cfg);
```

Then, from your UART RX interrupt (or a polling loop that checks a
"byte available" flag):

```c
modbus_slave_on_byte_received(&slave, received_byte);
```

And, from your main loop or a periodic timer tick firing faster than
your configured inter-frame silence threshold (a good rule of thumb:
4-10x faster, e.g. every 100-200 us at 19200 bps):

```c
modbus_slave_poll(&slave);
```

That's the entire integration surface. No other library function needs
to be called, and nothing in `src/` needs to change per target.

A complete port in one file is
[examples/stm32f446/main.c](../examples/stm32f446/main.c): receive interrupt,
RS-485 driver enable, "transmission complete" flag and a 32-bit microsecond timer.

## Checklist

- [ ] `transmit()` sends bytes in order with no inserted gaps, and (if
      RS-485) correctly sequences driver-enable around the physical
      transmission, not just the FIFO push.
- [ ] `get_time_us()` is monotonic and resolves well under one
      character time at your baud rate.
- [ ] `modbus_slave_poll()` is called often enough to notice the
      inter-frame silence promptly (don't bury it behind a slow,
      blocking main-loop task). If it was held up, only the newest frame
      is answered; `stat_frames_missed` counts the others and should
      stay at 0.
- [ ] `modbus_slave_set_strict_gap(&slave, 1)` is on only if every byte
      reaches the engine within half a character time. With a receive
      FIFO, DMA or a polling loop, leave it off: valid frames would be
      discarded.
- [ ] Register/coil block tables are `static` (or otherwise have a
      lifetime that outlives the `modbus_slave_t` instance) and are
      sorted by ascending `start_address` with no overlaps.
- [ ] `modbus_slave_poll()` runs in the main loop, a task, or an
      interrupt that cannot preempt `modbus_slave_on_byte_received()`.
      The receive interrupt may preempt `modbus_slave_poll()` at any
      point, with no lock.
- [ ] If the two calls run on different cores, or in tasks that can
      preempt each other, both are guarded by the same lock in your port.

## Modbus TCP

The library has no sockets, so it works with lwIP, an Ethernet chip with its
own TCP, or an operating system. The application does this:

1. Listen on port 502 (`MODBUS_TCP_PORT`) and accept connections. Keep a fixed number of
   `modbus_tcp_conn_t`, one for each connection you allow.
2. On a new connection, call `modbus_tcp_init()` with the map and a `send`
   function.
3. When data arrives, call `modbus_tcp_receive()` with it. Any size is fine.
4. Close the connection when the function does not return `MODBUS_TCP_OK`,
   or when the client closes it.

[examples/tcp_demo/demo_server.c](../examples/tcp_demo/demo_server.c) does all of this
with POSIX sockets, and [examples/lwip/modbus_lwip.c](../examples/lwip/modbus_lwip.c)
with lwIP. If you use lwIP, start with
[that example](../examples/stm32f446_tcp/README.md) instead of the list below.

- [ ] `send` takes the whole response or returns non-zero. With lwIP, compare
      `tcp_sndbuf()` with the length, then use `tcp_write()` with
      `TCP_WRITE_FLAG_COPY`, because the library reuses the buffer.
- [ ] If all places are taken, close the connection that has been unused for the
      longest time. The Modbus TCP guide recommends this. Otherwise clients
      that vanished keep new ones out.
- [ ] TCP keep-alive or a timeout of your own finds dead connections.
- [ ] Small segments go out at once (`TCP_NODELAY`, or `tcp_nagle_disable()`
      in lwIP), or answers can be late.
- [ ] Everything that uses one register map runs in one task or main loop, or
      behind one lock. That includes an RTU slave with the same map: call
      `modbus_slave_poll()` and `modbus_tcp_receive()` from the same place.
      The serial receive interrupt needs no lock, because it does not touch
      the map.
- [ ] The network is separate and trusted, see [security.md](security.md).
