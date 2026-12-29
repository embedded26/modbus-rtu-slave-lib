"""Modbus RTU frames for the board tests. The checksum is computed here bit by bit, not with the library's table."""


def frame(request):
    data = bytes.fromhex(request)
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if crc & 1 else 0)
    return list(data + crc.to_bytes(2, "little"))


def frame_text(request):
    return " ".join(f"{byte:02x}" for byte in frame(request))
