#!/usr/bin/env python3
"""
slip_bridge.py -- connects this PC to a device that speaks IP over a serial line (SLIP, RFC 1055).

It creates a network interface, so every program on this PC can reach the device by its IP address:

    sudo python3 slip_bridge.py /dev/ttyACM0
    ping 192.168.7.2

It needs Linux, rights to create a network interface, and pyserial, which requirements.txt
brings along. On Windows run it in WSL 2.
"""
import argparse
import fcntl
import os
import select
import struct
import subprocess
import sys
import time

import serial

END, ESC, ESC_END, ESC_ESC = b"\xc0", b"\xdb", b"\xdb\xdc", b"\xdb\xdd"
TUNSETIFF, IFF_TUN, IFF_NO_PI = 0x400454CA, 0x0001, 0x1000
MTU = 576  # SLIP_MAX_SIZE in examples/stm32f446_tcp/lwipopts.h


def encode(packet: bytes) -> bytes:
    # The END in front ends whatever noise the line has brought before.
    return END + packet.replace(ESC, ESC_ESC).replace(END, ESC_END) + END


def decode(frame: bytes) -> bytes:
    return frame.replace(ESC_END, END).replace(ESC_ESC, ESC)


def is_ipv4(packet: bytes) -> bool:
    """The kernel refuses anything else, such as the rest of a damaged packet."""
    return len(packet) >= 20 and packet[0] >> 4 == 4 and int.from_bytes(packet[2:4], "big") == len(packet)


def open_tun(name: str, pc: str, device: str) -> int:
    tun = os.open("/dev/net/tun", os.O_RDWR)
    fcntl.ioctl(tun, TUNSETIFF, struct.pack("16sH22x", name.encode(), IFF_TUN | IFF_NO_PI))
    # With an MTU below 1280 the kernel also keeps IPv6 off the line, which the device does not know.
    # The short queue drops packets that a busy line cannot carry soon, so nobody waits for seconds.
    subprocess.run(["ip", "link", "set", name, "mtu", str(MTU), "txqueuelen", "10"], check=True)
    subprocess.run(["ip", "address", "add", pc, "peer", device, "dev", name], check=True)
    subprocess.run(["ip", "link", "set", name, "up"], check=True)
    return tun


def main() -> int:
    parser = argparse.ArgumentParser(description="Network interface for a device with SLIP on a serial line")
    parser.add_argument("port", help="serial port, such as /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--device", default="192.168.7.2", help="address of the device")
    parser.add_argument("--pc", default="192.168.7.1", help="address of this PC on the line")
    parser.add_argument("--name", default="slip0", help="name of the network interface")
    args = parser.parse_args()

    line = serial.Serial(args.port, args.baud, timeout=0)
    tun = open_tun(args.name, args.pc, args.device)
    print(f"SLIP_BRIDGE_READY={args.name} {args.pc} -> {args.device}", flush=True)

    received = b""
    line_free_at = 0.0  # packets wait in the queue of the interface, and not in the serial driver
    while True:
        wait = max(0.0, line_free_at - time.monotonic())
        ready, _, _ = select.select([line] if wait else [line, tun], [], [], wait or None)
        if tun in ready:
            packet = os.read(tun, 2048)
            if is_ipv4(packet):
                line_free_at = time.monotonic() + line.write(encode(packet)) * 10 / args.baud
        if line in ready:
            *frames, received = (received + line.read(4096)).split(END)
            received = received[-2 * MTU:]  # noise without an end mark must not pile up
            for packet in map(decode, frames):
                if is_ipv4(packet):
                    os.write(tun, packet)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(0)
