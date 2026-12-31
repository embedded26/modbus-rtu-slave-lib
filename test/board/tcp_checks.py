"""Checks for the Modbus TCP firmware on the emulated board, with plain sockets. Used by run_tcp.sh.

tcp_checks.py load SECONDS   four clients send 16 requests at a time; every answer must be right
tcp_checks.py flood LINE     sends pings without a gap for four seconds and counts the echoes
tcp_checks.py uptime         prints the seconds since the reset of the device
"""
import os
import pathlib
import select
import socket
import struct
import sys
import threading
import time

ADDRESS = ("192.168.7.2", 502)
AT_ONCE = 16  # the most that the Modbus TCP guide lets a client have open


def request(number, function, address, count):
    return struct.pack(">HHHBBHH", number, 0, 6, 1, function, address, count)


def receive(sock, size):
    data = b""
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise ConnectionError("closed by the device")
        data += part
    return data


def with_checksum(data, position):
    total = sum(struct.unpack(f">{len(data) // 2}H", data))
    total = (total & 0xFFFF) + (total >> 16)
    total = ~(total + (total >> 16)) & 0xFFFF
    return data[:position] + total.to_bytes(2, "big") + data[position + 2:]


def flood(path):
    """Send echo requests back to back. Every one must be answered."""
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "examples/tools"))
    from slip_bridge import encode

    icmp = with_checksum(struct.pack(">BBHHH", 8, 0, 0, 1, 1) + bytes(500), 2)
    header = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(icmp), 0, 0, 64, 1, 0,
                         socket.inet_aton("192.168.7.1"), socket.inet_aton("192.168.7.2"))
    packet = encode(with_checksum(header, 10) + icmp)
    count = 4 * 11520 // len(packet)
    waiting = packet * count
    received = 0
    line = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    end = time.monotonic() + 20
    while waiting and time.monotonic() < end:
        readable, writable, _ = select.select([line], [line], [], 1)
        if writable:
            waiting = waiting[os.write(line, waiting):]
        if readable:
            received += len(os.read(line, 4096))
    while select.select([line], [], [], 1.5)[0]:
        received += len(os.read(line, 4096))
    os.close(line)
    print(f"{received // len(packet)} echoes for {count} requests")
    return received // len(packet) == count


def uptime():
    with socket.create_connection(ADDRESS, timeout=10) as sock:
        sock.sendall(request(1, 4, 0, 1))
        return int.from_bytes(receive(sock, 11)[9:], "big")


def client(end, results):
    done = 0
    try:
        with socket.create_connection(ADDRESS, timeout=20) as sock:
            sock.sendall(request(0, 3, 0, 2))
            registers = receive(sock, 13)[9:]
            while time.monotonic() < end:
                sock.sendall(b"".join(request(n, 3, 0, 2) for n in range(done, done + AT_ONCE)))
                for n in range(done, done + AT_ONCE):
                    expected = struct.pack(">HHHBBB", n, 0, 7, 1, 3, 4) + registers
                    answer = receive(sock, len(expected))
                    if answer != expected:
                        raise ValueError(f"request {n}: {answer.hex()} is not {expected.hex()}")
                done = (done + AT_ONCE) % 0x8000
        results.append(done)
    except (OSError, ValueError) as error:
        print(f"client failed after {done} answers: {error}")


def load(seconds):
    before = uptime()
    results = []
    threads = [threading.Thread(target=client, args=(time.monotonic() + seconds, results)) for _ in range(4)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    after = uptime()
    print(f"answers for each client: {results}, device time {before} s to {after} s")
    return len(results) == 4 and min(results) > 0 and after > before


if __name__ == "__main__":
    if sys.argv[1] == "uptime":
        print(uptime())
    elif sys.argv[1] == "flood":
        sys.exit(0 if flood(sys.argv[2]) else 1)
    else:
        sys.exit(0 if load(float(sys.argv[2])) else 1)
