# API Reference

Public headers live in `include/`. This document describes every
public type and function; see the header files themselves for the
full Doxygen-style comments.

## `modbus_crc.h`

| Function | Description |
|---|---|
| `uint16_t modbus_crc16(const uint8_t *data, size_t len)` | CRC16 (Modbus poly 0xA001) over a buffer. `data == NULL` returns the initial value `0xFFFF` (`MODBUS_CRC16_INIT`). |
| `uint16_t modbus_crc16_update(uint16_t crc, uint8_t byte)` | Fold one more byte into a running CRC accumulator; start with `MODBUS_CRC16_INIT`. Useful for byte-at-a-time ISR-driven CRC accumulation. |

## `modbus_transport.h`

```c
typedef struct modbus_transport_s {
    int (*transmit)(void *ctx, const uint8_t *data, size_t len);
    uint32_t (*get_time_us)(void *ctx);
    void *ctx;
} modbus_transport_t;
```

Both function pointers are mandatory; `modbus_slave_init()` returns
`MODBUS_SLAVE_ERR_INVALID_ARG` if either is `NULL`. See
[porting-guide.md](porting-guide.md) for what each callback must
guarantee.

## `modbus_regmap.h`

Describes an application's data model as arrays of "blocks" (contiguous
address ranges), each backed by application-owned static storage.

```c
typedef struct modbus_register_block_s {
    uint16_t start_address;
    uint16_t count;
    uint16_t *storage;
    uint8_t read_only;
    modbus_reg_validate_cb validate;   /* may be NULL */
    modbus_reg_changed_cb on_change;   /* may be NULL */
    void *user_ctx;
} modbus_register_block_t;

typedef struct modbus_coil_block_s {
    uint16_t start_address;
    uint16_t count;
    uint8_t *storage;      /* bit-packed, Modbus wire order */
    uint8_t read_only;
    modbus_coil_validate_cb validate;  /* may be NULL */
    modbus_coil_changed_cb on_change;  /* may be NULL */
    void *user_ctx;
} modbus_coil_block_t;

typedef struct modbus_regmap_s {
    const modbus_register_block_t *holding_regs;
    size_t holding_reg_block_count;
    const modbus_register_block_t *input_regs;
    size_t input_reg_block_count;
    const modbus_coil_block_t *coils;
    size_t coil_block_count;
    const modbus_coil_block_t *discrete_inputs;
    size_t discrete_input_block_count;
} modbus_regmap_t;
```

| Function | Description |
|---|---|
| `modbus_regmap_read_registers(blocks, block_count, address, count, out)` | Read `count` contiguous 16-bit registers. Fails with `MODBUS_REGMAP_ERR_BAD_ADDRESS` if the range isn't fully covered (a gap between blocks counts as uncovered). |
| `modbus_regmap_write_register(blocks, block_count, address, value)` | Write one register, running `validate` then `on_change`. |
| `modbus_regmap_write_registers(blocks, block_count, address, count, values)` | Write `count` contiguous registers **atomically**: every write is validated before any is applied. |
| `modbus_regmap_read_coil` / `read_coils` | Same, for single-bit coils/discrete inputs; multi-bit reads pack results exactly as the Modbus wire format does. |
| `modbus_regmap_write_coil` / `write_coils` | Same write semantics (including atomicity) as the register equivalents, values are 0/1. |

Return codes (`modbus_regmap_status_t`): `MODBUS_REGMAP_OK`,
`MODBUS_REGMAP_ERR_BAD_ADDRESS`, `MODBUS_REGMAP_ERR_READ_ONLY`,
`MODBUS_REGMAP_ERR_REJECTED_VALUE`.

## `modbus_slave.h`

```c
modbus_slave_status_t modbus_slave_init(modbus_slave_t *inst, const modbus_slave_config_t *config);
void modbus_slave_set_strict_gap(modbus_slave_t *inst, int enabled);  /* optional, off by default */
void modbus_slave_on_byte_received(modbus_slave_t *inst, uint8_t byte);
void modbus_slave_poll(modbus_slave_t *inst);
modbus_slave_state_t modbus_slave_get_state(const modbus_slave_t *inst);
```

`modbus_slave_set_strict_gap()` discards frames with more than 1.5 characters of
silence between two bytes. Read [when it is safe](porting-guide.md#checklist)
before turning it on.

### `modbus_slave_config_t`

| Field | Meaning |
|---|---|
| `slave_address` | This device's Modbus address, 1-247. 0 and 248-255 are rejected by `modbus_slave_init()`. |
| `regmap` | Pointer to an application-owned, `static`/const-lifetime `modbus_regmap_t`. Not copied; must outlive the slave instance. |
| `transport` | A `modbus_transport_t` (copied by value into the instance). |
| `baud_rate` | Used only to compute RTU timing thresholds. |
| `bits_per_char` | Total bits per serial character (start+data+parity+stop), typically 10 or 11. |

### Return/status codes

- `modbus_slave_status_t`: `MODBUS_SLAVE_OK`,
  `MODBUS_SLAVE_ERR_INVALID_ARG` (bad config at init time),
  `MODBUS_SLAVE_ERR_NOT_READY` (reserved for future use).
- `modbus_slave_state_t`: `MODBUS_STATE_IDLE`, `MODBUS_STATE_RECEIVING`,
  `MODBUS_STATE_PROCESSING`, `MODBUS_STATE_RESPONDING` -- see
  [low-level-design.md](low-level-design.md) for the state diagram.

## `modbus_tcp.h`

```c
modbus_tcp_status_t modbus_tcp_init(modbus_tcp_conn_t *conn, const modbus_tcp_config_t *config);
modbus_tcp_status_t modbus_tcp_receive(modbus_tcp_conn_t *conn, const uint8_t *data, size_t len);
```

One `modbus_tcp_conn_t` belongs to one TCP connection. Call
`modbus_tcp_init()` when the connection opens, and `modbus_tcp_receive()` with
the bytes that arrive, in pieces of any size. It answers every request that
is complete before it returns. See
[porting-guide.md](porting-guide.md#modbus-tcp) for what the application adds.

### `modbus_tcp_config_t`

| Field | Meaning |
|---|---|
| `regmap` | The register map, as for the RTU slave. The two may use the same one. |
| `send` | `int send(void *ctx, const uint8_t *data, size_t len)`. Must take the whole response, by sending or by queueing a copy, and return 0. Any other result ends the connection. |
| `ctx` | Passed to `send`, such as a socket. May be `NULL`. |

### Return codes

| `modbus_tcp_status_t` | Meaning |
|---|---|
| `MODBUS_TCP_OK` | Go on, also if a request is still incomplete. |
| `MODBUS_TCP_ERR_CLOSE` | Close the connection: the header has an impossible length, or `send` failed. Further data is ignored until `modbus_tcp_init()`. |
| `MODBUS_TCP_ERR_INVALID_ARG` | A pointer, the map or `send` is missing. |

The counters `stat_frames_received`, `stat_frames_ok`, `stat_exceptions_sent`
and `stat_frames_discarded` in `modbus_tcp_conn_t` may be read.
`MODBUS_TCP_PORT` is 502, the registered port.

## Function codes and exceptions

RTU and TCP support the same ones.

| Code | Name | Request layout (after the function code) | Success response layout |
|---|---|---|---|
| 0x01 | Read Coils | start_addr(2) qty(2) | byte_count(1) coil_bits(ceil(qty/8)) |
| 0x02 | Read Discrete Inputs | start_addr(2) qty(2) | byte_count(1) bits(ceil(qty/8)) |
| 0x03 | Read Holding Registers | start_addr(2) qty(2) | byte_count(1) regs(qty*2) |
| 0x04 | Read Input Registers | start_addr(2) qty(2) | byte_count(1) regs(qty*2) |
| 0x05 | Write Single Coil | addr(2) value(2, 0xFF00/0x0000) | echo of request |
| 0x06 | Write Single Register | addr(2) value(2) | echo of request |
| 0x0F | Write Multiple Coils | start(2) qty(2) byte_count(1) data(byte_count) | start(2) qty(2) |
| 0x10 | Write Multiple Registers | start(2) qty(2) byte_count(1) data(byte_count) | start(2) qty(2) |
| 0x16 | Mask Write Register | addr(2) and_mask(2) or_mask(2) | echo of request |
| 0x17 | Read/Write Multiple Registers | read_start(2) read_qty(2) write_start(2) write_qty(2) byte_count(1) data(byte_count) | byte_count(1) regs(read_qty*2) |

0x16 and 0x17 work on holding registers. 0x16 sets the register to
`(value AND and_mask) OR (or_mask AND NOT and_mask)`, and the `validate` callback
gets that result. 0x17 writes first and then reads, so registers in both ranges
are returned with their new values.

Limits enforced by the engine (`ILLEGAL_DATA_VALUE` if exceeded): read
coils/discrete inputs 1-2000, read registers 1-125, write multiple
coils 1-1968, write multiple registers 1-123, and for 0x17 read 1-125 and
write 1-121 -- these are the limits defined by the Modbus Application Protocol specification, not
arbitrary choices.

Exception codes (`modbus_exception_code_t`): `MODBUS_EXC_ILLEGAL_FUNCTION`
(0x01), `MODBUS_EXC_ILLEGAL_DATA_ADDRESS` (0x02),
`MODBUS_EXC_ILLEGAL_DATA_VALUE` (0x03), `MODBUS_EXC_SLAVE_DEVICE_FAILURE`
(0x04, reserved for application use via a register-map callback that
could, in a future extension, signal a hardware fault).

## Minimal usage example

```c
#include "modbus_slave.h"

static uint16_t holding[4];
static modbus_register_block_t holding_blocks[] = {
    {0, 4, holding, 0 /* read-write */, NULL, NULL, NULL}
};
static modbus_regmap_t regmap = { holding_blocks, 1, NULL, 0, NULL, 0, NULL, 0 };

static modbus_slave_t slave;

void app_init(modbus_transport_t my_transport)
{
    modbus_slave_config_t cfg = {
        .slave_address = 1,
        .regmap = &regmap,
        .transport = my_transport,
        .baud_rate = 19200,
        .bits_per_char = 11,
    };
    modbus_slave_init(&slave, &cfg);
}

/* Call from the UART RX interrupt: */
void uart_rx_isr(uint8_t byte) { modbus_slave_on_byte_received(&slave, byte); }

/* Call from the main loop, as fast as practical: */
void app_main_loop_tick(void) { modbus_slave_poll(&slave); }
```
