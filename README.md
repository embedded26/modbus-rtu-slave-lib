# modbus-rtu-slave-lib

[![CI](https://github.com/embedded26/modbus-rtu-slave-lib/actions/workflows/ci.yml/badge.svg)](https://github.com/embedded26/modbus-rtu-slave-lib/actions/workflows/ci.yml)
[![OpenSSF Scorecard](https://api.scorecard.dev/projects/github.com/embedded26/modbus-rtu-slave-lib/badge)](https://scorecard.dev/viewer/?uri=github.com/embedded26/modbus-rtu-slave-lib)

A portable, transport-agnostic embedded C library implementing a
**Modbus slave** device for **RTU** (serial) and **TCP**, suitable for bare-metal microcontrollers
with no RTOS or libc dependency beyond `<stdint.h>`/`<string.h>`.
Written following the spirit of MISRA C: no dynamic allocation, no
recursion, bounded loops, explicit fixed-width types.

```mermaid
flowchart LR
    M[Modbus master<br/>SCADA / PLC / HMI] <-- "RTU over RS-485" --> S["This library<br/>(runs on any MCU)"]
    M <-- "TCP over your network stack" --> S
    S --> APP[Your application<br/>sensors / actuators]
```

## Features

- Function codes 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10, 0x16, 0x17, with
  correct Modbus exception responses (Illegal Function, Illegal Data
  Address, Illegal Data Value, Slave Device Failure).
- Modbus TCP for any network stack. The library opens no sockets: you pass
  it the received bytes, and it finds and answers the requests. RTU and TCP
  can serve the same register map at the same time.
- Broadcast address (0) on RTU handled per spec: processed, no response sent.
- Table-driven CRC16 (Modbus polynomial 0xA001), verified against
  published Modbus CRC16 test vectors.
- Transport abstraction: the library never touches a UART register
  directly -- see [docs/porting-guide.md](docs/porting-guide.md).
- Static, no-malloc register/coil map with per-block read-only flags,
  write-validation hooks, and value-changed notification hooks.
- Explicit frame-reception state machine, usable from both
  interrupt-driven and polling designs.
- CMake build (static lib + CTest unit tests + examples) and an
  equivalent plain Makefile.
- 87 unit tests and a random-input test, plus a real byte-level end-to-end
  demonstration against an independent Python `pymodbus` master, over a
  POSIX pseudo-terminal and over TCP.

## Quickstart

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

or, without CMake:

```sh
make test
```

Run the example simulated device (temperature/humidity sensor + 2
relay outputs) over a PTY, and drive it with the included Python
test-master script:

```sh
./build/examples/modbus_pty_demo &
# prints, e.g.: MODBUS_PTY_PATH=/dev/pts/3
pip install -r examples/tools/requirements.txt
python3 examples/tools/modbus_master_test.py /dev/pts/3
```

The same device as a TCP server:

```sh
./build/examples/modbus_tcp_demo &
# prints: MODBUS_TCP_LISTENING=127.0.0.1:1502
python3 examples/tools/modbus_master_test.py 127.0.0.1:1502
```

## Run it on an STM32 without the board

[examples/stm32f446](examples/stm32f446) is a complete device for the
Nucleo-F446RE: USART1 with even parity, an RS-485 driver-enable pin and a
hardware timer, without vendor libraries. `make test-board` builds it, installs
the [Renode](https://renode.io) emulator into `.renode` and runs the same ELF file
that you would flash on an emulated STM32F446RE. It needs `gcc-arm-none-eabi`,
`libnewlib-arm-none-eabi`, curl and Python 3.

The example has not run on a physical board yet.
[docs/testing.md](docs/testing.md#on-an-emulated-stm32f446) lists what the
emulator checks and what only a board can show.

## Modbus TCP with lwIP on an STM32

[examples/stm32f446_tcp](examples/stm32f446_tcp) is a Modbus TCP server for four
clients without an RTOS. The server itself,
[examples/lwip/modbus_lwip.c](examples/lwip/modbus_lwip.c), knows no hardware and is
meant for your own project, with Ethernet too. The Nucleo-F446RE has no Ethernet, so the example
uses its USB cable. It is tested on the emulated board, not on a real one yet.

## Using the library in your own project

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

void uart_rx_isr(uint8_t byte) { modbus_slave_on_byte_received(&slave, byte); }
void main_loop_tick(void)      { modbus_slave_poll(&slave); }
```

For Modbus TCP, keep one `modbus_tcp_conn_t` per connection and pass it what
your network stack receives:

```c
#include "modbus_tcp.h"

static modbus_tcp_conn_t conn;

/* my_send(ctx, data, len) sends or queues all bytes and returns 0. */
void on_connect(void *socket)
{
    const modbus_tcp_config_t cfg = { &regmap, my_send, socket };
    modbus_tcp_init(&conn, &cfg);
}

void on_data(void *socket, const uint8_t *data, size_t len)
{
    if (modbus_tcp_receive(&conn, data, len) != MODBUS_TCP_OK) { my_close(socket); }
}
```

See [docs/api.md](docs/api.md) for the full API and
[docs/porting-guide.md](docs/porting-guide.md) for what a new
MCU/transport port needs to implement.

## Porting to a new MCU in short

Implement two function pointers -- `transmit()` and `get_time_us()` --
against your UART and a free-running timer; nothing else in `src/`
changes. See [docs/porting-guide.md](docs/porting-guide.md).

## Repository layout

```
include/    Public headers (modbus_slave.h, modbus_tcp.h, modbus_transport.h, modbus_regmap.h, modbus_crc.h)
src/        Portable implementation (no hardware-specific code)
test/       Unit test suite (CTest), plus the deterministic mock transport
examples/   STM32F446 firmware for RTU and TCP, lwIP server, demo devices for the PC, and the pymodbus test-master script
docs/       Architecture, low-level design, API reference, porting guide, testing, security, ADRs
```

## Documentation

Start at [docs/README.md](docs/README.md) for the full documentation
index (architecture, low-level design, API reference, porting guide,
testing, security, and architecture decision records).

## License

MIT -- see [LICENSE](LICENSE).
