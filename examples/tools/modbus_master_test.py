#!/usr/bin/env python3
"""
modbus_master_test.py -- external validation tool, NOT part of the library.

This script is a thin Modbus RTU *master* built on top of the third-party
`pymodbus` package, used purely to exercise examples/pty_demo/demo_device
(the Modbus RTU *slave* built from this repository's C library) over a
real serial-like byte stream (a POSIX pseudo-terminal). It proves, from
the outside, that the C slave implementation produces byte-correct,
spec-compliant Modbus RTU responses.

It is intentionally kept out of the C build: the library itself has zero
Python/runtime dependencies. This script is a developer/CI convenience
for end-to-end verification only.

Usage:
    python3 modbus_master_test.py /dev/pts/N

Exit code is 0 if every check passes, non-zero otherwise.
"""
import sys

from pymodbus.client import ModbusSerialClient
from pymodbus.pdu import ExceptionResponse


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <pty-slave-path>", file=sys.stderr)
        return 2

    port = sys.argv[1]
    client = ModbusSerialClient(
        port=port,
        baudrate=19200,
        bytesize=8,
        parity="N",
        stopbits=1,
        timeout=2,
    )

    if not client.connect():
        print(f"ERROR: could not open {port}", file=sys.stderr)
        return 1

    ok = True

    try:
        # --- 1. Read Holding Registers (setpoint=220, fan=40) ----------
        rr = client.read_holding_registers(address=0, count=2, device_id=1)
        print(f"[1] Read Holding Registers [0..1] -> {rr.registers if not rr.isError() else rr}")
        if rr.isError() or rr.registers != [220, 40]:
            print("    UNEXPECTED initial holding register values")
            ok = False

        # --- 2. Write Single Register then re-read ----------------------
        wr = client.write_register(address=0, value=180, device_id=1)
        print(f"[2] Write Single Register addr=0 value=180 -> "
              f"{'EXCEPTION ' + str(wr.exception_code) if isinstance(wr, ExceptionResponse) else 'OK'}")
        if isinstance(wr, ExceptionResponse):
            print("    UNEXPECTED exception on a legal write")
            ok = False

        rr2 = client.read_holding_registers(address=0, count=1, device_id=1)
        print(f"    Re-read holding register [0] -> {rr2.registers if not rr2.isError() else rr2}")
        if rr2.isError() or rr2.registers != [180]:
            print("    Write was not reflected by subsequent read")
            ok = False

        # --- 3. Deliberately invalid request: out-of-range address ------
        bad = client.read_holding_registers(address=9999, count=1, device_id=1)
        is_exc = isinstance(bad, ExceptionResponse)
        print(f"[3] Read Holding Registers addr=9999 (invalid) -> "
              f"{'EXCEPTION code=' + str(bad.exception_code) if is_exc else bad}")
        if not is_exc or bad.exception_code != 2:
            print("    Expected ILLEGAL_DATA_ADDRESS (2) exception, did not get one")
            ok = False

        # --- 4. Read Input Registers (simulated temperature/humidity) ---
        ir = client.read_input_registers(address=0, count=2, device_id=1)
        print(f"[4] Read Input Registers [0..1] (temp, humidity) -> "
              f"{ir.registers if not ir.isError() else ir}")
        if ir.isError():
            ok = False

        # --- 5. Write Single Coil (relay 0 ON) then read it back --------
        wc = client.write_coil(address=0, value=True, device_id=1)
        print(f"[5] Write Single Coil addr=0 value=ON -> "
              f"{'EXCEPTION' if isinstance(wc, ExceptionResponse) else 'OK'}")
        rc = client.read_coils(address=0, count=1, device_id=1)
        print(f"    Read Coils [0] -> {rc.bits[:1] if not rc.isError() else rc}")
        if rc.isError() or not rc.bits[0]:
            ok = False

        # --- 6. Write Multiple Registers ---------------------------------
        wm = client.write_registers(address=0, values=[150, 60], device_id=1)
        print(f"[6] Write Multiple Registers [0,1]=[150,60] -> "
              f"{'EXCEPTION' if isinstance(wm, ExceptionResponse) else 'OK'}")
        rm = client.read_holding_registers(address=0, count=2, device_id=1)
        print(f"    Re-read holding registers [0..1] -> {rm.registers if not rm.isError() else rm}")
        if rm.isError() or rm.registers != [150, 60]:
            ok = False

        # --- 7. Write a value the device rejects (setpoint > 50.0C) ------
        wr_bad = client.write_register(address=0, value=999, device_id=1)
        is_exc2 = isinstance(wr_bad, ExceptionResponse)
        print(f"[7] Write Single Register addr=0 value=999 (over limit) -> "
              f"{'EXCEPTION code=' + str(wr_bad.exception_code) if is_exc2 else 'OK (unexpected)'}")
        if not is_exc2 or wr_bad.exception_code != 3:
            print("    Expected ILLEGAL_DATA_VALUE (3) exception, did not get one")
            ok = False

    finally:
        client.close()

    print()
    print("RESULT:", "ALL CHECKS PASSED" if ok else "SOME CHECKS FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
