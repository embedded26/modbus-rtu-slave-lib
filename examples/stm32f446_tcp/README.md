# Modbus TCP with lwIP on an STM32

A Modbus TCP server for four clients on a Nucleo-F446RE, with
[lwIP](https://github.com/lwip-tcpip/lwip) and without an RTOS.

The STM32F446 has no Ethernet, so IP runs over the serial port in the board's
USB cable (SLIP, 115200 baud). Everything above that is the same as on a
network: the Modbus client connects to `192.168.7.2`, port 502.

| File | Contents |
|---|---|
| [`../lwip/modbus_lwip.c`](../lwip/modbus_lwip.c) | The server. It knows no hardware: take this file for your own project |
| [`main.c`](main.c) | Register map, serial line, clock, watchdog |
| [`lwipopts.h`](lwipopts.h) | lwIP options, with the reason for each size |
| [`../tools/slip_bridge.py`](../tools/slip_bridge.py) | Gives a Linux PC a network interface to the board |

## Without a board

```sh
make test-lwip            # the server with the real lwIP, on the PC
make tcp-board            # builds build-make/modbus_tcp_f446re.elf
sudo make test-tcp-board  # runs it on an emulated STM32F446; root is for the network interface
```

[docs/testing.md](../../docs/testing.md#modbus-tcp-with-lwip) says what these tests
show and what they cannot show.

## With a board

This has not been tried on a real board yet. Copy the program to the board, for example with OpenOCD:

```sh
openocd -f board/st_nucleo_f4.cfg -c "program build-make/modbus_tcp_f446re.elf verify reset exit"
```

Then, on Linux:

```sh
pip install -r examples/tools/requirements.txt
sudo python3 examples/tools/slip_bridge.py /dev/ttyACM0   # leave it running
ping 192.168.7.2
python3 examples/tools/modbus_master_test.py 192.168.7.2:502
```

With a virtual environment, give `sudo` the path of its Python, such as
`sudo .venv/bin/python3`. On Windows, do this in WSL 2 and pass the board to it
[with usbipd](https://learn.microsoft.com/windows/wsl/connect-usb). Start the board again before each run of
`modbus_master_test.py`, because it expects the default values.

## With Ethernet

1. Take `modbus_lwip.c` and `modbus_lwip.h`, and the library in `src/` and `include/`.
2. Use the Ethernet driver and the lwIP start code of your chip, such as the ones
   that STM32CubeMX generates. lwIP must be 2.1 or newer.
3. Set in `lwipopts.h`: `LWIP_TCP_KEEPALIVE` to 1, and
   `MEMP_NUM_TCP_PCB`, `MEMP_NUM_TCP_SEG`, `MEM_SIZE` and `PBUF_POOL_SIZE` as in [`lwipopts.h`](lwipopts.h). Compute them again if `TCP_MSS` is larger.
4. Call `modbus_lwip_start(&server, &regmap, MODBUS_TCP_PORT)` once after the
   network interface is added. With an RTOS, call it between `LOCK_TCPIP_CORE()` and
   `UNLOCK_TCPIP_CORE()`, and hold the same lock wherever else you use the register map.

Two points about security:

- lwIP 2.2.1, the newest release, can be stopped from the network by one crafted TCP segment
  ([CVE-2026-147166](https://security-tracker.debian.org/tracker/CVE-2026-147166)).
  Set `TCP_QUEUE_OOSEQ` to 0, or use a newer commit as
  [`tools/get-lwip.sh`](../../tools/get-lwip.sh) does.
- lwIP numbers its connections in a way that others can guess. On a network with more
  than your own devices, define `LWIP_HOOK_TCP_ISN`. On a cable between two devices it does not matter.
