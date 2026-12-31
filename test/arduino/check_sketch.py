#!/usr/bin/env python3
"""Checks examples/arduino_rtu_slave from outside, with pymodbus as the master.

    python3 check_sketch.py /dev/ttyACM0     # a real board, on its USB port
    python3 check_sketch.py /dev/pts/N       # a simulated Uno, see run_uno.sh
"""
import sys
import time

from pymodbus.client import ModbusSerialClient


def main() -> int:
    client = ModbusSerialClient(port=sys.argv[1], baudrate=19200, timeout=1)
    if not client.connect():
        print(f"Cannot open {sys.argv[1]}", file=sys.stderr)
        return 1
    time.sleep(2)  # opening the port resets an Uno

    def register() -> list[int]:
        return client.read_holding_registers(address=0, count=1, device_id=1).registers

    failed = 0

    def check(name: str, good: bool) -> None:
        nonlocal failed
        failed += not good
        print(f"{'ok    ' if good else 'FAILED'}  {name}")

    check("the analogue input can be read", len(client.read_input_registers(address=0, count=1, device_id=1).registers) == 1)
    check("the blink time starts at 1", register() == [1])
    client.write_register(address=0, value=2, device_id=1)
    check("a new blink time is stored", register() == [2])
    check("61 seconds is refused with exception 3",
          client.write_register(address=0, value=61, device_id=1).exception_code == 3)
    check("the refused value changed nothing", register() == [2])
    client.write_coil(address=0, value=True, device_id=1)
    check("the LED coil is on", client.read_coils(address=0, count=1, device_id=1).bits[0])
    check("100 reads in a row are all answered", all(register() == [2] for _ in range(100)))
    client.close()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
