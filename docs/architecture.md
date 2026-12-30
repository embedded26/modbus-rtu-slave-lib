# Architecture

## Context

This project is a portable, bare-metal-friendly **Modbus slave**
library for RTU and TCP: C code that an embedded application links against to make an
MCU respond to Modbus requests from a master (SCADA system, PLC,
HMI, or another gateway). It is a *library*, not a standalone service:
there is no process and no OS assumed. For Modbus TCP the application
brings the network stack; the library only sees the bytes. The diagram
shows the RTU case.

```mermaid
flowchart LR
    subgraph MASTER["Modbus RTU Master"]
        SCADA[SCADA / PLC / HMI]
    end
    subgraph BUS["RS-485 serial bus"]
        WIRE[/" "/]
    end
    subgraph MCU["Microcontroller (this library runs here)"]
        UART[UART peripheral]
        PORT[Transport port<br/>modbus_transport_t]
        ENGINE[modbus_slave engine]
        MAP[Register / coil map]
        APP[Application logic<br/>sensors, actuators]
    end
    SCADA -- "Modbus RTU frames" --> WIRE
    WIRE --> UART
    UART --> PORT
    PORT --> ENGINE
    ENGINE --> MAP
    MAP --> APP
```

The library never talks to `UART` directly; it talks to a small
function-pointer interface (`modbus_transport_t`) that the application
implements once per target. Everything above that line -- framing, CRC,
function-code dispatch, exceptions -- is portable, hardware-independent
C.

## Module decomposition

```mermaid
flowchart TB
    subgraph PUBLIC["include/ (public API)"]
        H1[modbus_slave.h]
        H5[modbus_tcp.h]
        H2[modbus_regmap.h]
        H3[modbus_transport.h]
        H4[modbus_crc.h]
    end
    subgraph CORE["src/ (portable core)"]
        S1[modbus_slave.c<br/>RTU framing]
        S5[modbus_tcp.c<br/>TCP framing]
        S4[modbus_pdu.c<br/>function codes]
        S2[modbus_regmap.c<br/>register/coil accessors]
        S3[modbus_crc.c<br/>CRC16 table]
    end
    subgraph PORTS["Port-specific (application-owned)"]
        P1[Real MCU UART port<br/>not included here]
        P2["examples/pty_demo/pty_transport.c<br/>(POSIX test harness only)"]
    end
    H1 --> S1
    H5 --> S5
    H2 --> S2
    H3 -.implemented by.-> P1
    H3 -.implemented by.-> P2
    S1 --> S4
    S5 --> S4
    S4 --> S2
    S1 --> S3
    S1 -- "calls through vtable" --> H3
```

| Module | Responsibility | Depends on |
|---|---|---|
| `modbus_crc` | CRC16 (poly 0xA001) over a byte buffer, or incrementally one byte at a time | nothing (stdint/stddef only) |
| `modbus_regmap` | Static, no-malloc lookup of holding/input registers and coils/discrete inputs across application-defined blocks; applies write validation and change-notification hooks | nothing |
| `modbus_pdu` (internal) | Function codes and exceptions: executes one request PDU on the register map and builds the response PDU | `modbus_regmap` |
| `modbus_slave` | RTU framing (byte timing / 3.5-char silence), CRC validation, address filtering | `modbus_crc`, `modbus_pdu`, `modbus_transport_t` |
| `modbus_tcp` | TCP framing: finds requests in the byte stream of one connection, checks the header, sends the answers through a callback | `modbus_pdu` |
| `modbus_transport_t` | Interface only (no .c file): `transmit()` and `get_time_us()` function pointers, implemented once per platform | nothing |

## Why this split

- **`modbus_crc` and `modbus_regmap` have zero knowledge of Modbus
  framing.** They are reusable in isolation (e.g. a bootloader wanting
  just the CRC, or a test harness wanting to poke the register map
  directly) and are trivially unit-testable without any transport at
  all -- see `test/test_crc.c` and `test/test_regmap.c`.
- **`modbus_pdu` does not know how a request arrived.** RTU and TCP
  differ only in what surrounds the PDU, so a function code is written and
  fixed once. See [ADR-0004](adr/0004-tcp-as-a-second-front-end.md).
- **`modbus_slave` owns all protocol state** in a single
  caller-allocated `modbus_slave_t` struct, so an application can run
  more than one slave instance (e.g. bridging two serial ports) without
  any global/static mutable state inside the library.
- **The transport is a vtable, not a link-time dependency.** The core
  engine is compiled once and linked unmodified into any target; only
  `modbus_transport_t`'s two function pointers change per port. See
  [ADR-0001](adr/0001-transport-agnostic-design.md) and
  [porting-guide.md](porting-guide.md).

## Request/response sequence (Read Holding Registers)

```mermaid
sequenceDiagram
    autonumber
    participant M as Modbus Master
    participant U as UART / Transport port
    participant E as modbus_slave engine
    participant R as Register map
    M->>U: RTU frame: 01 03 00 00 00 02 C4 0B
    loop each received byte
        U->>E: modbus_slave_on_byte_received(byte)
    end
    Note over E: 3.5-char silence elapses
    E->>E: modbus_slave_poll() detects silence
    E->>E: validate CRC, check address
    E->>R: modbus_regmap_read_registers(addr=0, qty=2)
    R-->>E: [220, 40]
    E->>E: build response PDU
    E->>U: transport.transmit(01 03 04 00DC 0028 3BD7)
    U-->>M: RTU response frame
```

## Failure handling

On RTU:

| Condition | Behavior |
|---|---|
| Frame too short to parse (< 4 bytes) | Silently discarded, no response |
| CRC mismatch | Silently discarded, no response (per Modbus RTU spec) |
| Address does not match this slave, and is not broadcast (0) | Silently discarded, no response |
| Broadcast address (0) | Request is processed and applied; no response is ever sent |
| PDU too short/long for its function code | Modbus exception `ILLEGAL_DATA_VALUE` (0x03) |
| Address/quantity not covered by the register map | Modbus exception `ILLEGAL_DATA_ADDRESS` (0x02) |
| Unknown function code | Modbus exception `ILLEGAL_FUNCTION` (0x01) |
| Value rejected by an application validation hook | Modbus exception `ILLEGAL_DATA_VALUE` (0x03) |
| Transport `transmit()` fails | Error code returned to the engine and ignored by design (no retry state machine on the slave side -- the master is responsible for retries, per the Modbus spec) |

On TCP the exceptions are the same. The rest differs, because TCP already
delivers the bytes complete and in order:

| Condition | Behavior |
|---|---|
| Protocol identifier is not 0 | Message skipped, no response |
| Length field below 2 or above 254 | `MODBUS_TCP_ERR_CLOSE`: the start of the next message is unknown |
| Any unit identifier, also 0 | Request is executed and answered; there is no broadcast on TCP |
| `send()` fails | `MODBUS_TCP_ERR_CLOSE` |

## Extensions

Modbus ASCII framing (an alternate serial encoding) and a
"diagnostics" function code (0x08) surfaced through the existing
statistics counters already tracked in `modbus_slave_t`.
