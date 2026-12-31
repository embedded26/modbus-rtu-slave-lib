# modbus-rtu-slave-lib

[![CI](https://github.com/embedded26/modbus-rtu-slave-lib/actions/workflows/ci.yml/badge.svg)](https://github.com/embedded26/modbus-rtu-slave-lib/actions/workflows/ci.yml)

A Modbus slave for microcontrollers, for **RTU** (serial) and **TCP**. It is plain C99 without
dynamic memory. It works with any UART, any network stack, and with or without an RTOS.

```mermaid
flowchart LR
    M[Modbus master<br/>SCADA / PLC / HMI] <-- "RTU over RS-485" --> S["This library<br/>(runs on any MCU)"]
    M <-- "TCP over your network stack" --> S
    S --> APP[Your application<br/>sensors / actuators]
```

- **Small:** 3.7 KB of flash on a Cortex-M0 with RTU and TCP, and 608 bytes of RAM for one RTU slave.
- **Easy to port:** you write two functions, one that sends bytes and one that returns the time.
- **No lock needed:** the receive interrupt may arrive at any moment while the main loop answers a request.
- **Your rules for writes:** a function of yours can refuse a value, and the master gets the correct exception.
- **Tested from outside:** in CI, an independent master (pymodbus) talks to the firmware on an
  emulated STM32F446 and a simulated Arduino Uno.

**It has not run on a physical board yet.** If you try it on one, please
[tell us how it went](https://github.com/embedded26/modbus-rtu-slave-lib/issues/new?template=hardware_report.yml),
also if everything worked.

## Try it in five minutes

### On an Arduino, with only a USB cable

1. Download this repository [as a ZIP file](https://github.com/embedded26/modbus-rtu-slave-lib/archive/refs/heads/main.zip).
   In the Arduino IDE, choose **Sketch > Include Library > Add .ZIP Library** and select it.
2. Open **File > Examples > modbus-rtu-slave-lib > arduino_rtu_slave** and upload it to an Uno or a Nano.
3. Close the serial monitor, and let the LED blink from your PC. The port is `COM3` or similar on Windows:

   ```sh
   pip install pymodbus pyserial
   python3 test/arduino/check_sketch.py /dev/ttyACM0
   ```

The [sketch](examples/arduino_rtu_slave/arduino_rtu_slave.ino) also shows how to connect an RS-485 transceiver,
and uses the second serial port on boards that have one.

### On Linux, without any hardware

```sh
make examples
./build-make/modbus_pty_demo &
# prints, for example: MODBUS_PTY_PATH=/dev/pts/3
pip install -r examples/tools/requirements.txt
python3 examples/tools/modbus_master_test.py /dev/pts/3
```

The demo is a device with a temperature sensor and two relays. The same device over TCP is
`./build-make/modbus_tcp_demo`, with the address `127.0.0.1:1502` for the script.

### On an emulated STM32

`make test-board` builds the firmware in [examples/stm32f446](examples/stm32f446), installs the
[Renode](https://renode.io) emulator into `.renode`, and runs the file that you would flash on a Nucleo-F446RE.
It needs `gcc-arm-none-eabi`, `libnewlib-arm-none-eabi`, curl and Python 3.

## Add it to your project

**PlatformIO**, in `platformio.ini`:

```ini
lib_deps = https://github.com/embedded26/modbus-rtu-slave-lib.git
```

**CMake:**

```cmake
include(FetchContent)
FetchContent_Declare(modbus
    GIT_REPOSITORY https://github.com/embedded26/modbus-rtu-slave-lib.git
    GIT_TAG v3.2.0)
FetchContent_MakeAvailable(modbus)
target_link_libraries(your_firmware PRIVATE modbus_rtu_slave)
```

**Anything else**, such as STM32CubeIDE or Keil: copy `src/` and `include/`, compile the `.c` files and add
`include/` to the include path.

### Modbus RTU

```c
#include "modbus_slave.h"

static uint16_t holding[4];
static const modbus_register_block_t holding_blocks[] = {
    /* first address, count, storage, read-only, check before a write, call after a write, context */
    {0, 4, holding, 0, NULL, NULL, NULL}
};
static const modbus_regmap_t regmap = { holding_blocks, 1, NULL, 0, NULL, 0, NULL, 0 };
static modbus_slave_t slave;

void app_init(modbus_transport_t my_transport) /* your two functions */
{
    modbus_slave_config_t cfg = {
        .slave_address = 1,
        .regmap = &regmap,
        .transport = my_transport,
        .baud_rate = 19200,
        .bits_per_char = 11, /* start, 8 data, parity, stop */
    };
    modbus_slave_init(&slave, &cfg);
}

void uart_rx_isr(uint8_t byte) { modbus_slave_on_byte_received(&slave, byte); }
void main_loop_tick(void)      { modbus_slave_poll(&slave); }
```

The [porting guide](docs/porting-guide.md) explains the two functions and has a checklist.
[examples/stm32f446/main.c](examples/stm32f446/main.c) is a complete port in one file.

### Modbus TCP

The library opens no sockets. Keep one `modbus_tcp_conn_t` for each connection, and pass it what your
network stack receives:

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

RTU and TCP can serve the same registers at the same time. For **lwIP** there is a ready server without
an RTOS, [examples/lwip/modbus_lwip.c](examples/lwip/modbus_lwip.c), and a
[complete STM32 example](examples/stm32f446_tcp) for four clients.

## What it supports

| Function code | |
|---|---|
| 0x01, 0x02 | Read coils, read discrete inputs |
| 0x03, 0x04 | Read holding registers, read input registers |
| 0x05, 0x06 | Write one coil, write one register |
| 0x0F, 0x10 | Write several coils, write several registers |
| 0x16, 0x17 | Mask write register, read and write registers in one request |

Broadcasts are executed and not answered, as the specification requires. The library is a slave only.
Modbus has no passwords or encryption, so read [docs/security.md](docs/security.md) before you connect a
device to a network.

## How it is tested

87 unit tests, one minute of fuzzing with sanitizers, static analysis and the emulated boards run on every change.
[docs/testing.md](docs/testing.md) lists what each part checks, and what only a real board can show.

## Take part

- **Questions and ideas:** [Discussions](https://github.com/embedded26/modbus-rtu-slave-lib/discussions)
- **A place to start:** [good first issues](https://github.com/embedded26/modbus-rtu-slave-lib/issues?q=is%3Aissue+is%3Aopen+label%3A%22good+first+issue%22)
- **What comes next:** [ROADMAP.md](ROADMAP.md)
- **How to send a change:** [CONTRIBUTING.md](CONTRIBUTING.md)

## Documentation

[docs/README.md](docs/README.md) is the index: architecture, API, porting guide, testing, security and the
reasons behind the design.

## License

[MIT](LICENSE)
