/**
 * @file pty_transport.h
 * @brief POSIX pseudo-terminal (PTY) transport -- TEST/DEMO HARNESS ONLY.
 *
 * This is explicitly NOT a production transport. It exists solely so that
 * the example "simulated device" can be driven end-to-end, over a real
 * byte-oriented serial-like channel, by an external Modbus master test
 * tool (see examples/tools/modbus_master_test.py) without requiring any
 * real UART hardware. A production port for an actual MCU must implement
 * modbus_transport_t against that MCU's real UART peripheral instead (see
 * docs/porting-guide.md).
 */
#ifndef PTY_TRANSPORT_H
#define PTY_TRANSPORT_H

#include "modbus_transport.h"

typedef struct pty_transport_s
{
    int master_fd;
    char slave_path[256];
} pty_transport_t;

/**
 * @brief Open a new PTY pair. The returned master_fd/slave_path can be
 * handed to an external tool (e.g. socat, or a pyserial/pymodbus client
 * pointed directly at slave_path) to talk Modbus RTU to this process.
 *
 * @return 0 on success, -1 on failure (errno set).
 */
int pty_transport_open(pty_transport_t *pty);

/** Close the PTY master file descriptor. */
void pty_transport_close(pty_transport_t *pty);

/** Build a modbus_transport_t vtable backed by this open PTY. */
modbus_transport_t pty_transport_make(pty_transport_t *pty);

/**
 * @brief Non-blocking read of up to one available byte from the PTY
 * master. Returns 1 and stores the byte in *out if a byte was available,
 * 0 if none was available (would block), or -1 on error.
 */
int pty_transport_try_read_byte(pty_transport_t *pty, unsigned char *out);

#endif /* PTY_TRANSPORT_H */
