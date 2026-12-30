#!/usr/bin/env python3
"""
modbus_master_test.py -- external validation tool, NOT part of the library.

A thin Modbus *master* on top of the third-party `pymodbus` package. It drives
one of the example devices built from this repository's C library, and proves
from the outside that the responses are byte-correct:

    python3 modbus_master_test.py /dev/pts/N        # RTU: modbus_pty_demo
    python3 modbus_master_test.py 127.0.0.1:1502    # TCP: modbus_tcp_demo

Start the device again before each run, because the script expects the
registers to have their default values.

It is intentionally kept out of the C build: the library itself has zero
Python/runtime dependencies.

Exit code is 0 if every check passes, non-zero otherwise.
"""
import socket
import sys

from pymodbus.client import ModbusSerialClient, ModbusTcpClient
from pymodbus.pdu import PDUexception


READ_SETPOINT = bytes([0, 0, 0, 0, 0, 6, 255, 3, 0, 0, 0, 1])


def receive(sock: socket.socket, size: int) -> bytes:
    """Read exactly `size` bytes, or fewer if the server closes."""
    data = b""
    while len(data) < size and (part := sock.recv(size - len(data))):
        data += part
    return data


def closed_by_server(sock: socket.socket) -> bool:
    try:
        return sock.recv(1) == b""
    except ConnectionResetError:
        return True


def check_tcp_stream(address: tuple[str, int]) -> bool:
    """What a well-behaved client library does not send."""
    ok = True

    # --- 10. Two and a half requests in one segment, then the rest -------
    with socket.create_connection(address, timeout=2) as sock:
        first, second, third = (bytes([0, n]) + READ_SETPOINT[2:] for n in (1, 2, 3))
        sock.sendall(first + second + third[:5])
        answers = receive(sock, 22)
        sock.sendall(third[5:])
        answers += receive(sock, 11)
        good = [answers[n:n + 9] for n in (0, 11, 22)] == [bytes([0, n, 0, 0, 0, 5, 255, 3, 2]) for n in (1, 2, 3)]
        print(f"[10] Three requests in two pieces -> {'answered in order' if good else answers.hex()}")
        ok &= good

    # --- 11. A header with an impossible length ---------------------------
    with socket.create_connection(address, timeout=2) as sock:
        sock.sendall(bytes([0, 1, 0, 0, 0xFF, 0xFF, 1]))
        good = closed_by_server(sock)
        print(f"[11] Impossible length -> {'connection closed' if good else 'STILL OPEN'}")
        ok &= good

    # --- 12. More clients than the server has places for ------------------
    socks = [socket.create_connection(address, timeout=2) for _ in range(5)]
    try:
        good = closed_by_server(socks[0])
        for sock in socks[1:]:
            sock.sendall(READ_SETPOINT)
            good &= len(receive(sock, 11)) == 11
        print(f"[12] Fifth client -> {'replaces the oldest one, the others go on' if good else 'UNEXPECTED'}")
        ok &= good
    finally:
        for sock in socks:
            sock.close()
    return ok


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <pty-slave-path | host:port>", file=sys.stderr)
        return 2

    port = sys.argv[1]
    host, colon, tcp_port = port.rpartition(":")
    if colon:
        client = ModbusTcpClient(host, port=int(tcp_port), timeout=2)
    else:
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
              f"{'EXCEPTION ' + str(wr.exception_code) if isinstance(wr, PDUexception) else 'OK'}")
        if isinstance(wr, PDUexception):
            print("    UNEXPECTED exception on a legal write")
            ok = False

        rr2 = client.read_holding_registers(address=0, count=1, device_id=1)
        print(f"    Re-read holding register [0] -> {rr2.registers if not rr2.isError() else rr2}")
        if rr2.isError() or rr2.registers != [180]:
            print("    Write was not reflected by subsequent read")
            ok = False

        # --- 3. Deliberately invalid request: out-of-range address ------
        bad = client.read_holding_registers(address=9999, count=1, device_id=1)
        is_exc = isinstance(bad, PDUexception)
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
              f"{'EXCEPTION' if isinstance(wc, PDUexception) else 'OK'}")
        rc = client.read_coils(address=0, count=1, device_id=1)
        print(f"    Read Coils [0] -> {rc.bits[:1] if not rc.isError() else rc}")
        if rc.isError() or not rc.bits[0]:
            ok = False

        # --- 6. Write Multiple Registers ---------------------------------
        wm = client.write_registers(address=0, values=[150, 60], device_id=1)
        print(f"[6] Write Multiple Registers [0,1]=[150,60] -> "
              f"{'EXCEPTION' if isinstance(wm, PDUexception) else 'OK'}")
        rm = client.read_holding_registers(address=0, count=2, device_id=1)
        print(f"    Re-read holding registers [0..1] -> {rm.registers if not rm.isError() else rm}")
        if rm.isError() or rm.registers != [150, 60]:
            ok = False

        # --- 7. Write a value the device rejects (setpoint > 50.0C) ------
        wr_bad = client.write_register(address=0, value=999, device_id=1)
        is_exc2 = isinstance(wr_bad, PDUexception)
        print(f"[7] Write Single Register addr=0 value=999 (over limit) -> "
              f"{'EXCEPTION code=' + str(wr_bad.exception_code) if is_exc2 else 'OK (unexpected)'}")
        if not is_exc2 or wr_bad.exception_code != 3:
            print("    Expected ILLEGAL_DATA_VALUE (3) exception, did not get one")
            ok = False

        # --- 8. Mask Write Register: 150 = 0x96, AND 0xF0, OR 0x05 -> 0x95 --
        mw = client.mask_write_register(address=0, and_mask=0x00F0, or_mask=0x0005, device_id=1)
        rm2 = client.read_holding_registers(address=0, count=1, device_id=1)
        print(f"[8] Mask Write Register addr=0 -> {mw if mw.isError() else 'OK'}, "
              f"register is now {rm2.registers if not rm2.isError() else rm2}")
        if mw.isError() or rm2.isError() or rm2.registers != [0x95]:
            ok = False

        # --- 9. Read/Write Multiple Registers: the write comes first ------
        rw = client.readwrite_registers(read_address=0, read_count=2, write_address=1, values=[70], device_id=1)
        print(f"[9] Read/Write Multiple Registers, write [1]=70, read [0..1] -> "
              f"{rw.registers if not rw.isError() else rw}")
        if rw.isError() or rw.registers != [0x95, 70]:
            ok = False

    finally:
        client.close()

    if colon:
        ok &= check_tcp_stream((host, int(tcp_port)))

    print()
    print("RESULT:", "ALL CHECKS PASSED" if ok else "SOME CHECKS FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
